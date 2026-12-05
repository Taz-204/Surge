#include "scripting/BindingRegistry.h"

#include "lualib.h"

#include <stdexcept>

namespace vortex::scripting {

namespace {

std::vector<std::string> splitPath(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t dot = s.find('.', start);
        if (dot == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, dot - start));
        start = dot + 1;
    }
    return out;
}

}  // namespace

void BindingRegistry::add(BindingSpec spec) {
    if (spec.name.rfind("vortex.", 0) != 0) {
        throw std::invalid_argument("binding name must start with 'vortex.': " + spec.name);
    }
    specs_.push_back(std::move(spec));
}

void BindingRegistry::installInto(lua_State* T, const CapabilitySet& grants) const {
    const int root = lua_gettop(T) + 1;
    lua_newtable(T);  // the `vortex` table

    for (const auto& spec : specs_) {
        if (!spec.capability.empty() && grants.count(spec.capability) == 0) {
            continue;  // not granted: the name simply does not exist for this script
        }

        // "vortex.log.info" -> {"vortex", "log", "info"}; the root is already created.
        const std::vector<std::string> parts = splitPath(spec.name);

        int cur = root;
        for (size_t i = 1; i + 1 < parts.size(); ++i) {
            lua_getfield(T, cur, parts[i].c_str());
            if (lua_isnil(T, -1)) {
                lua_pop(T, 1);
                lua_newtable(T);
                lua_pushvalue(T, -1);
                lua_setfield(T, cur, parts[i].c_str());  // leaves the new table on top
            }
            cur = lua_gettop(T);
        }

        if (spec.upvalue) {
            lua_pushlightuserdata(T, spec.upvalue);
            lua_pushcclosure(T, spec.fn, spec.name.c_str(), 1);
        } else {
            lua_pushcfunction(T, spec.fn, spec.name.c_str());
        }
        lua_setfield(T, cur, parts.back().c_str());
        lua_settop(T, root);  // drop intermediates, keep `vortex` on top
    }

    lua_setglobal(T, "vortex");
}

}  // namespace vortex::scripting
