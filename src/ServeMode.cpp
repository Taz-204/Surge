#include "ServeMode.h"

#include "ipc/LineChannel.h"
#include "ipc/Session.h"
#include "plugins/PluginConfig.h"
#include "plugins/PluginLoader.h"
#include "scripting/VMManager.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

namespace vortex::host {

std::vector<std::string> splitArgs(const std::string& commandLine) {
    std::vector<std::string> out;
    std::istringstream ss(commandLine);
    std::string token;
    while (ss >> token) {
        out.push_back(token);
    }
    return out;
}

bool hasArg(const std::vector<std::string>& args, const std::string& flag) {
    for (const auto& a : args) {
        if (a == flag) {
            return true;
        }
    }
    return false;
}

bool loadPlugins(const std::vector<std::string>& args, plugins::PluginLoader& loader, std::ostream& log) {
    std::string configPath;
    for (size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == "--plugins") {
            configPath = args[i + 1];
        }
    }
    if (configPath.empty()) {
        return true;  // no plugins requested
    }

    std::string err;
    const std::vector<std::string> names = plugins::readPluginConfig(configPath, err);
    if (!err.empty()) {
        log << err << "\n";
        return false;
    }

    std::vector<std::string> problems;
    const int loaded = loader.loadAll(names, plugins::executableDirectory(), problems);
    log << "plugins loaded: " << loaded << "\n";
    for (const auto& p : problems) {
        log << "plugin problem: " << p << "\n";
    }
    return true;
}

int runServeStdio(const std::vector<std::string>& args, std::istream& in, std::ostream& out) {
    const char* token = std::getenv("VORTEX_SESSION_TOKEN");
    if (!token || !*token) {
        std::cerr << "VORTEX_SESSION_TOKEN must be set\n";
        return 2;
    }

    scripting::VMManager vm;
    plugins::PluginLoader loader(vm);  // declared after vm, so it unloads first
    if (!loadPlugins(args, loader, std::cerr)) {
        return 2;
    }

    ipc::StreamChannel channel(in, out);
    ipc::serveConnection(channel, vm, token);
    return 0;
}

}  // namespace vortex::host
