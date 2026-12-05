#include "plugins/PluginLoader.h"

#include <exception>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vortex::plugins {

PluginLoader::PluginLoader(scripting::VMManager& vm) : vm_(vm) {}

PluginLoader::~PluginLoader() {
    unloadAll();
}

int PluginLoader::registerCallback(void* ctx, const char* name, const char* capability,
                                   VortexBindingFn fn, void* userdata) {
    auto* self = static_cast<PluginLoader*>(ctx);
    if (!name || !fn) {
        return VORTEX_PLUGIN_ERROR;
    }

    self->bindings_.push_back(PluginBinding{fn, userdata, std::string(name), true});
    PluginBinding& record = self->bindings_.back();
    try {
        self->vm_.addBinding(scripting::BindingSpec{name, capability ? capability : "",
                                                    &pluginTrampoline, &record});
    } catch (const std::exception&) {
        self->bindings_.pop_back();  // invalid name, for example one without the "vortex." prefix
        return VORTEX_PLUGIN_ERROR;
    }
    return VORTEX_PLUGIN_OK;
}

void PluginLoader::logCallback(void* ctx, VortexLogLevel level, const char* message) {
    auto* self = static_cast<PluginLoader*>(ctx);
    const scripting::LogLevel lvl = level == VORTEX_LOG_WARN    ? scripting::LogLevel::Warn
                                  : level == VORTEX_LOG_ERROR   ? scripting::LogLevel::Error
                                                                : scripting::LogLevel::Info;
    std::string text = message ? message : "";
    if (!self->currentPlugin_.empty()) {
        text = "[" + self->currentPlugin_ + "] " + text;
    }
    self->vm_.hostLog(lvl, text);
}

int PluginLoader::loadAll(const std::vector<std::string>& paths, const std::string& baseDir,
                          std::vector<std::string>& errors) {
#ifdef _WIN32
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(fs::path(baseDir) / "plugins", ec);
    int loaded = 0;

    for (const auto& entry : paths) {
        // Resolve symlinks and ".." first, then require the result to stay inside plugins/.
        const fs::path target = fs::weakly_canonical(root / entry, ec);
        const fs::path rel = target.lexically_relative(root);
        if (ec || rel.empty() || rel == "." || rel.begin()->string() == "..") {
            errors.push_back("plugin path rejected (must be inside plugins/): " + entry);
            continue;
        }

        // A full path with LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR keeps dependency lookup out of the
        // current folder.
        const std::wstring wpath = target.wstring();
        HMODULE mod = LoadLibraryExW(wpath.c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!mod) {
            errors.push_back("could not load " + entry);
            continue;
        }

        auto init = reinterpret_cast<VortexPluginInitFn>(GetProcAddress(mod, VORTEX_PLUGIN_INIT_SYMBOL));
        if (!init) {
            FreeLibrary(mod);
            errors.push_back(entry + ": no " VORTEX_PLUGIN_INIT_SYMBOL " export");
            continue;
        }

        VortexHostApi api{};
        api.abiVersion = VORTEX_PLUGIN_ABI_VERSION;
        api.hostContext = this;
        api.registerBinding = &PluginLoader::registerCallback;
        api.log = &PluginLoader::logCallback;

        VortexPluginInfo info{};
        currentPlugin_ = entry;
        const int rc = init(&api, &info);
        currentPlugin_.clear();

        if (rc != VORTEX_PLUGIN_OK || info.abiVersion != VORTEX_PLUGIN_ABI_VERSION) {
            FreeLibrary(mod);
            errors.push_back(entry + ": init failed or ABI version mismatch");
            continue;
        }

        LoadedPlugin plugin;
        plugin.path = target.string();
        plugin.name = info.name ? info.name : entry;
        plugin.version = info.version ? info.version : "";
        plugin.module = mod;
        plugin.shutdown = reinterpret_cast<VortexPluginShutdownFn>(
            GetProcAddress(mod, VORTEX_PLUGIN_SHUTDOWN_SYMBOL));
        plugins_.push_back(plugin);
        ++loaded;
    }
    return loaded;
#else
    (void)paths;
    (void)baseDir;
    errors.push_back("plugins are supported on Windows only");
    return 0;
#endif
}

void PluginLoader::unloadAll() {
    // Deactivate bindings first, so a script reloaded after this point gets an error, not a call
    // into code that is about to be unloaded.
    for (auto& b : bindings_) {
        b.active = false;
    }

#ifdef _WIN32
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
        if (it->shutdown) {
            it->shutdown();
        }
        FreeLibrary(static_cast<HMODULE>(it->module));
    }
#endif
    plugins_.clear();
}

}  // namespace vortex::plugins
