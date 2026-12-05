#pragma once

#include <iosfwd>
#include <string>
#include <vector>

namespace vortex::plugins {
class PluginLoader;
}

namespace vortex::host {

// Splits a command line on spaces. Quoted arguments are not supported.
std::vector<std::string> splitArgs(const std::string& commandLine);
bool hasArg(const std::vector<std::string>& args, const std::string& flag);

// Reads "--plugins <config>" from args and loads the listed plugins from <exe folder>/plugins.
// Progress and problems go to log. Returns false only if the config itself cannot be read.
bool loadPlugins(const std::vector<std::string>& args, plugins::PluginLoader& loader, std::ostream& log);

// --serve-stdio: one protocol session over the given streams. The session token comes from
// the VORTEX_SESSION_TOKEN environment variable. Diagnostics go to stderr, never to the protocol stream.
int runServeStdio(const std::vector<std::string>& args, std::istream& in, std::ostream& out);

}  // namespace vortex::host
