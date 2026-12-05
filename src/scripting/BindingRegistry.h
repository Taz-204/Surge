#pragma once

#include "scripting/ScriptTypes.h"

#include "lua.h"

#include <string>
#include <vector>

namespace vortex::scripting {

struct BindingSpec {
    std::string name;        // full path, e.g. "vortex.log.info"
    std::string capability;  // empty means always available
    lua_CFunction fn;
    // Optional. When set, fn receives it as lua_upvalueindex(1), which lets one
    // C function serve many bindings (used by plugin trampolines).
    void* upvalue = nullptr;
};

// Holds every host function the VM can expose. Each script receives only the
// bindings whose capability it was granted, so an ungranted call fails the same
// way as any unknown name (the table is absent, so indexing it errors).
class BindingRegistry {
public:
    // Throws std::invalid_argument if the name does not start with "vortex.".
    void add(BindingSpec spec);

    // Builds the `vortex` global on the given thread's sandboxed environment.
    // Call after luaL_sandboxthread(T).
    void installInto(lua_State* T, const CapabilitySet& grants) const;

    const std::vector<BindingSpec>& specs() const { return specs_; }

private:
    std::vector<BindingSpec> specs_;
};

}  // namespace vortex::scripting
