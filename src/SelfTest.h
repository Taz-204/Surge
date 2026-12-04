#pragma once

#include <ostream>

namespace vortex::host {

// Runs the built-in checks for failure isolation, capability denial, and hot reload with rollback.
// Writes one line per check to `out`. Returns true only if every check passes.
bool runSelfTest(std::ostream& out);

}  // namespace vortex::host
