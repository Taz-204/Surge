#include "bindings/CoreBindings.h"

#include "scripting/VMManager.h"

#include "lua.h"
#include "lualib.h"

namespace vortex::scripting {

namespace {

int logWithLevel(lua_State* L, LogLevel level) {
    if (!lua_isstring(L, 1)) {
        luaL_error(L, "vortex: log expects a string message");
    }
    size_t len = 0;
    const char* msg = lua_tolstring(L, 1, &len);

    // The VMManager is stored in the shared callbacks userdata, so every thread can reach it.
    auto* vm = static_cast<VMManager*>(lua_callbacks(L)->userdata);
    vm->emitLog(level, std::string_view(msg, len));
    return 0;
}

int logInfo(lua_State* L)  { return logWithLevel(L, LogLevel::Info); }
int logWarn(lua_State* L)  { return logWithLevel(L, LogLevel::Warn); }
int logError(lua_State* L) { return logWithLevel(L, LogLevel::Error); }

}  // namespace

void registerCoreBindings(BindingRegistry& registry) {
    registry.add({"vortex.log.info",  "log", logInfo});
    registry.add({"vortex.log.warn",  "log", logWarn});
    registry.add({"vortex.log.error", "log", logError});
}

}  // namespace vortex::scripting
