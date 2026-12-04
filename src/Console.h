#pragma once

#include <istream>
#include <ostream>

namespace vortex::host {

// Text console: load, run, reload, unload, list, errors. Reads commands from `in`
// and writes results to `out`. Returns 0 on normal exit.
int runConsole(std::istream& in, std::ostream& out);

}  // namespace vortex::host
