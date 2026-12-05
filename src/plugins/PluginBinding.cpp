#include "plugins/PluginBinding.h"

#include "lua.h"
#include "lualib.h"

#include <cstddef>
#include <string>

namespace vortex::plugins {

int pluginTrampoline(lua_State* L) {
    auto* binding = static_cast<PluginBinding*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!binding || !binding->active || !binding->fn) {
        luaL_error(L, "vortex: plugin binding is not available");
    }

    int rc = VORTEX_PLUGIN_ERROR;
    char output[8192] = {};
    {
        // C++ objects live in this block only. luaL_* may raise an error, and that must not
        // skip destructors that are still pending.
        size_t len = 0;
        const char* arg = luaL_checklstring(L, 1, &len);
        std::string input(arg, len);
        rc = binding->fn(binding->userdata, input.c_str(), output, sizeof(output));
    }
    output[sizeof(output) - 1] = '\0';

    if (rc != VORTEX_PLUGIN_OK) {
        luaL_error(L, "vortex: plugin binding '%s' failed (code %d)", binding->name.c_str(), rc);
    }
    lua_pushstring(L, output);
    return 1;
}

}  // namespace vortex::plugins
