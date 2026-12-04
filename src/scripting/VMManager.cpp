#include "scripting/VMManager.h"

#include "bindings/CoreBindings.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cstdlib>
#include <stdexcept>

namespace vortex::scripting {

// Per-script bookkeeping. Lives in the map, so its address is stable.
struct ScriptInfo {
    ScriptId id = 0;
    std::string name;
    ScriptState state = ScriptState::Loaded;
    CapabilitySet grants;
    lua_State* thread = nullptr;
    int threadRef = 0;  // registry ref that keeps the thread alive
};

namespace {

std::string errorString(lua_State* T) {
    const char* s = lua_tostring(T, -1);
    return s ? std::string(s) : std::string("<non-string error>");
}

}  // namespace

VMManager::VMManager(VMConfig cfg) : cfg_(cfg) {
    alloc_.limit = cfg_.memoryLimitBytes;

    L_ = lua_newstate(&VMManager::allocate, &alloc_);
    if (!L_) {
        throw std::runtime_error("lua_newstate failed");
    }

    lua_callbacks(L_)->userdata = this;
    lua_callbacks(L_)->interrupt = &VMManager::onInterrupt;

    luaL_openlibs(L_);
    luaL_sandbox(L_);  // makes library tables read-only; required before luaL_sandboxthread

    registerCoreBindings(registry_);
}

VMManager::~VMManager() {
    if (L_) {
        lua_close(L_);  // frees all threads and their stacks
    }
}

void* VMManager::allocate(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* st = static_cast<AllocState*>(ud);
    // Luau passes a type tag in osize when ptr is null, so only trust osize for live blocks.
    const size_t oldSize = ptr ? osize : 0;

    if (nsize == 0) {
        std::free(ptr);
        st->used -= oldSize;
        return nullptr;
    }
    if (st->used - oldSize + nsize > st->limit) {
        return nullptr;  // Luau turns this into a memory error in the running script
    }
    void* p = std::realloc(ptr, nsize);
    if (p) {
        st->used = st->used - oldSize + nsize;
    }
    return p;
}

void VMManager::onInterrupt(lua_State* L, int gc) {
    if (gc >= 0) {
        return;  // GC-step callbacks: raising errors here is not safe
    }
    auto* vm = static_cast<VMManager*>(lua_callbacks(L)->userdata);
    if (!vm->deadlineActive_) {
        return;
    }
    if (std::chrono::steady_clock::now() < vm->deadline_) {
        return;
    }
    vm->deadlineActive_ = false;
    vm->budgetHit_ = true;
    luaL_error(L, "execution time budget exceeded");
}

ScriptId VMManager::load(std::string name, std::string_view source, CapabilitySet grants) {
    const ScriptId id = nextId_++;
    ScriptInfo& s = scripts_[id];
    s.id = id;
    s.name = std::move(name);
    s.grants = std::move(grants);

    // Compile to bytecode first. Luau reports compile errors as bytecode whose
    // first byte is '\0', followed by the message.
    lua_CompileOptions opts{};
    size_t bcLen = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &bcLen);
    if (!bc || bcLen == 0 || bc[0] == '\0') {
        std::string msg = (bc && bcLen > 1) ? std::string(bc + 1, bcLen - 1) : std::string("compile failed");
        std::free(bc);
        reportError(s, ErrorPhase::Compile, std::move(msg), {});
        s.state = ScriptState::Failed;
        return id;
    }

    // One thread per script, anchored in the registry so it is not collected early.
    s.thread = lua_newthread(L_);
    s.threadRef = lua_ref(L_, -1);  // does not pop, so remove the thread ourselves
    lua_pop(L_, 1);

    luaL_sandboxthread(s.thread);
    registry_.installInto(s.thread, s.grants);

    const std::string chunkname = "@" + s.name;
    const int status = luau_load(s.thread, chunkname.c_str(), bc, bcLen, 0);
    std::free(bc);

    if (status != LUA_OK) {
        reportError(s, ErrorPhase::Compile, errorString(s.thread), {});
        lua_pop(s.thread, 1);
        s.state = ScriptState::Failed;
        return id;
    }

    s.state = ScriptState::Loaded;  // main function sits on the thread's stack
    return id;
}

ScriptState VMManager::run(ScriptId id) {
    ScriptInfo* s = find(id);
    if (!s) {
        return ScriptState::Unloaded;
    }
    if (s->state != ScriptState::Loaded && s->state != ScriptState::Suspended) {
        return s->state;
    }

    current_ = s;
    budgetHit_ = false;
    deadline_ = std::chrono::steady_clock::now() + cfg_.timeSlice;
    deadlineActive_ = true;
    s->state = ScriptState::Running;

    const int status = lua_resume(s->thread, nullptr, 0);

    deadlineActive_ = false;
    current_ = nullptr;

    if (status == LUA_OK) {
        s->state = ScriptState::Finished;
    } else if (status == LUA_YIELD) {
        s->state = ScriptState::Suspended;
    } else {
        std::string msg = errorString(s->thread);

        // Best-effort traceback from the errored thread's stack.
        luaL_traceback(L_, s->thread, nullptr, 0);
        std::string tb = errorString(L_);
        lua_pop(L_, 1);

        ErrorPhase phase = ErrorPhase::Runtime;
        if (budgetHit_) {
            phase = ErrorPhase::Budget;
        } else if (msg.find("vortex: ") != std::string::npos) {
            phase = ErrorPhase::Binding;  // host bindings prefix their errors with "vortex: "
        }

        reportError(*s, phase, std::move(msg), std::move(tb));
        s->state = ScriptState::Failed;
    }
    return s->state;
}

void VMManager::unload(ScriptId id) {
    ScriptInfo* s = find(id);
    if (!s || s->state == ScriptState::Running || s->state == ScriptState::Unloaded) {
        return;
    }
    lua_unref(L_, s->threadRef);
    s->threadRef = 0;
    s->thread = nullptr;
    s->state = ScriptState::Unloaded;
}

ScriptState VMManager::stateOf(ScriptId id) const {
    const ScriptInfo* s = find(id);
    return s ? s->state : ScriptState::Unloaded;
}

void VMManager::emitLog(LogLevel level, std::string_view msg) {
    if (!logSink_) {
        return;
    }
    const ScriptId id = current_ ? current_->id : 0;
    const std::string_view name = current_ ? std::string_view(current_->name)
                                           : std::string_view("<host>");
    logSink_(level, id, name, msg);
}

ScriptInfo* VMManager::find(ScriptId id) {
    auto it = scripts_.find(id);
    return it == scripts_.end() ? nullptr : &it->second;
}

const ScriptInfo* VMManager::find(ScriptId id) const {
    auto it = scripts_.find(id);
    return it == scripts_.end() ? nullptr : &it->second;
}

void VMManager::reportError(const ScriptInfo& s, ErrorPhase phase, std::string message, std::string traceback) {
    ScriptError e{s.id, s.name, phase, std::move(message), std::move(traceback),
                  std::chrono::system_clock::now()};
    errors_.push_back(e);
    if (errorSink_) {
        errorSink_(e);
    }
}

}  // namespace vortex::scripting
