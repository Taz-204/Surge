#include "scripting/VMManager.h"

#include "bindings/CoreBindings.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cstdlib>
#include <stdexcept>

namespace vortex::scripting {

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
    luaL_sandbox(L_);  // required before luaL_sandboxthread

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

bool VMManager::prepare(const CapabilitySet& grants, const std::string& name, std::string_view source,
                        Prepared& out, std::string& err) {
    // Luau reports compile errors as bytecode whose first byte is '\0'.
    lua_CompileOptions opts{};
    size_t bcLen = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &bcLen);
    if (!bc || bcLen == 0 || bc[0] == '\0') {
        err = (bc && bcLen > 1) ? std::string(bc + 1, bcLen - 1) : std::string("compile failed");
        std::free(bc);
        return false;
    }

    // One thread per version, anchored in the registry so it is not collected.
    lua_State* T = lua_newthread(L_);
    const int ref = lua_ref(L_, -1);  // does not pop
    lua_pop(L_, 1);

    luaL_sandboxthread(T);
    registry_.installInto(T, grants);

    const std::string chunkname = "@" + name;
    const int status = luau_load(T, chunkname.c_str(), bc, bcLen, 0);  // env 0 = this thread's globals
    std::free(bc);

    if (status != LUA_OK) {
        err = errorString(T);
        lua_pop(T, 1);
        lua_unref(L_, ref);
        return false;
    }

    out.thread = T;
    out.ref = ref;
    return true;
}

ScriptId VMManager::load(std::string name, std::string_view source, CapabilitySet grants) {
    const ScriptId id = nextId_++;
    ScriptInfo& s = scripts_[id];
    s.id = id;
    s.name = std::move(name);
    s.grants = std::move(grants);
    s.source.assign(source);

    Prepared p;
    std::string err;
    if (!prepare(s.grants, s.name, source, p, err)) {
        reportError(s, ErrorPhase::Compile, std::move(err), {});
        s.state = ScriptState::Failed;
        return id;
    }

    s.thread = p.thread;
    s.threadRef = p.ref;
    s.state = ScriptState::Loaded;
    s.version = 1;
    s.unconfirmed = true;
    return id;
}

bool VMManager::reload(ScriptId id, std::string_view source) {
    ScriptInfo* s = find(id);
    if (!s || s->state == ScriptState::Running || s->state == ScriptState::Unloaded) {
        return false;
    }

    Prepared p;
    std::string err;
    if (!prepare(s->grants, s->name, source, p, err)) {
        reportError(*s, ErrorPhase::Compile, err, {});
        hostLog(LogLevel::Warn, "reload of '" + s->name + "' rejected; current version kept");
        return false;
    }

    lua_unref(L_, s->threadRef);  // safe when threadRef is 0
    s->thread = p.thread;
    s->threadRef = p.ref;
    s->source.assign(source);
    s->state = ScriptState::Loaded;
    s->unconfirmed = true;
    ++s->version;

    hostLog(LogLevel::Info, "reloaded '" + s->name + "' as version " + std::to_string(s->version));
    return true;
}

void VMManager::rollback(ScriptInfo& s) {
    Prepared p;
    std::string err;
    if (!prepare(s.grants, s.name, s.goodSource, p, err)) {
        s.state = ScriptState::Failed;
        hostLog(LogLevel::Error, "rollback of '" + s.name + "' failed: " + err);
        return;
    }

    lua_unref(L_, s.threadRef);
    s.thread = p.thread;
    s.threadRef = p.ref;
    s.source = s.goodSource;
    s.state = ScriptState::Loaded;
    s.unconfirmed = false;
    ++s.version;

    hostLog(LogLevel::Warn, "rolled back '" + s.name + "' to its last working version");
}

ScriptState VMManager::run(ScriptId id, std::chrono::milliseconds budget) {
    ScriptInfo* s = find(id);
    if (!s) {
        return ScriptState::Unloaded;
    }
    if (s->state != ScriptState::Loaded && s->state != ScriptState::Suspended) {
        return s->state;
    }

    current_ = s;
    budgetHit_ = false;
    deadline_ = std::chrono::steady_clock::now() + budget;
    deadlineActive_ = true;
    s->state = ScriptState::Running;

    const int status = lua_resume(s->thread, nullptr, 0);

    deadlineActive_ = false;
    current_ = nullptr;

    if (status == LUA_OK || status == LUA_YIELD) {
        s->state = (status == LUA_OK) ? ScriptState::Finished : ScriptState::Suspended;
        if (s->unconfirmed) {
            // The first run of this version finished cleanly, so it becomes the rollback target.
            s->unconfirmed = false;
            s->goodSource = s->source;
            s->hasGood = true;
        }
        return s->state;
    }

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

    if (s->unconfirmed && s->hasGood) {
        rollback(*s);  // the new version failed its first run: restore the last good one
    } else {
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

std::string VMManager::nameOf(ScriptId id) const {
    const ScriptInfo* s = find(id);
    return s ? s->name : std::string();
}

std::vector<ScriptSummary> VMManager::list() const {
    std::vector<ScriptSummary> out;
    out.reserve(scripts_.size());
    for (const auto& [id, s] : scripts_) {
        out.push_back(ScriptSummary{id, s.name, s.state, s.version});
    }
    return out;
}

void VMManager::emitLog(LogLevel level, std::string_view msg) {
    if (current_) {
        dispatchLog(level, current_->id, current_->name, msg);
    } else {
        dispatchLog(level, 0, "<host>", msg);
    }
}

void VMManager::hostLog(LogLevel level, std::string_view msg) {
    dispatchLog(level, 0, "<host>", msg);
}

void VMManager::dispatchLog(LogLevel level, ScriptId id, std::string_view name, std::string_view msg) {
    if (!logSink_) {
        return;
    }
    logSink_(++logSeq_, level, id, name, msg);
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
