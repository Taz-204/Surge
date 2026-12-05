#pragma once

#include "vortex/plugin_api.h"

#include <string>

struct lua_State;

namespace vortex::plugins {

// Host-side record for one binding a plugin registered. The VM keeps a pointer to it as the
// binding's upvalue, so it must outlive every VM that has the binding installed.
struct PluginBinding {
    VortexBindingFn fn = nullptr;
    void* userdata = nullptr;
    std::string name;
    bool active = true;  // cleared when the owning plugin is unloaded
};

// The Lua function every plugin binding points at. It converts the script's string argument,
// calls the plugin, and returns the plugin's output as a string.
int pluginTrampoline(lua_State* L);

}  // namespace vortex::plugins
