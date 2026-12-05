#pragma once

#include <string>
#include <vector>

namespace vortex::host {

// Windows only. Serves the JSON protocol on \\.\pipe\vortex-script-host-<username>.
// The pipe's ACL allows only the current user, remote clients are rejected, and each
// connection must send hello with the token from %LOCALAPPDATA%\VortexScriptHost\session.token.
// The token file is created fresh at each start and deleted on exit.
// Returns the process exit code.
int runPipeServe(const std::vector<std::string>& args);

}  // namespace vortex::host
