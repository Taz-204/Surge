#pragma once

#include "scripting/BindingRegistry.h"

namespace vortex::scripting {

// Registers the built-in bindings every VM gets (currently vortex.log.*).
void registerCoreBindings(BindingRegistry& registry);

}  // namespace vortex::scripting
