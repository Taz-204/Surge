#pragma once

#include "plugins/PluginBinding.h"
#include "scripting/VMManager.h"
#include "vortex/plugin_api.h"

#include <deque>
#include <string>
#include <vector>

namespace vortex::plugins {

struct LoadedPlugin {
    std::string path;
    std::string name;
    std::string version;
    void* module = nullptr;  // HMODULE on Windows
    VortexPluginShutdownFn shutdown = nullptr;
};

// Loads plugin DLLs from <baseDir>/plugins and registers their bindings with the VM.
// Windows only. On other platforms, loadAll reports that plugins are unavailable.
class PluginLoader {
public:
    explicit PluginLoader(scripting::VMManager& vm);
    ~PluginLoader();

    PluginLoader(const PluginLoader&) = delete;
    PluginLoader& operator=(const PluginLoader&) = delete;

    // `paths` are relative to <baseDir>/plugins and must resolve inside that folder.
    // Returns the number of plugins loaded. Problems are appended to `errors`.
    int loadAll(const std::vector<std::string>& paths, const std::string& baseDir,
                std::vector<std::string>& errors);

    // Runs each plugin's shutdown hook and unloads it. Stop all scripts first.
    void unloadAll();

    const std::vector<LoadedPlugin>& plugins() const { return plugins_; }

private:
    static int registerCallback(void* ctx, const char* name, const char* capability,
                                VortexBindingFn fn, void* userdata);
    static void logCallback(void* ctx, VortexLogLevel level, const char* message);

    scripting::VMManager& vm_;
    std::deque<PluginBinding> bindings_;  // deque keeps element addresses stable
    std::vector<LoadedPlugin> plugins_;
    std::string currentPlugin_;  // plugin being initialized, for log attribution
};

}  // namespace vortex::plugins
