/*
 * Vortex plugin ABI, version 1.
 *
 * A plugin is a DLL that exports vortex_plugin_init. The host calls it once after loading.
 * The plugin registers bindings through the host API table. Scripts call those bindings
 * as vortex.<name>(string) and receive a string back.
 *
 * Plugins never receive VM pointers, Lua state, or host memory. Strings cross the boundary
 * as NUL-terminated C strings. Plugin-owned strings must stay valid for the life of the plugin.
 */
#ifndef VORTEX_PLUGIN_API_H
#define VORTEX_PLUGIN_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define VORTEX_PLUGIN_EXPORT __declspec(dllexport)
#else
#define VORTEX_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VORTEX_PLUGIN_ABI_VERSION 1u

#define VORTEX_PLUGIN_OK 0
#define VORTEX_PLUGIN_ERROR 1

typedef enum VortexLogLevel {
    VORTEX_LOG_INFO = 0,
    VORTEX_LOG_WARN = 1,
    VORTEX_LOG_ERROR = 2
} VortexLogLevel;

/*
 * A binding implemented by a plugin. Called with the script's string argument.
 * Write the result as a NUL-terminated string into output (capacity bytes, including the NUL).
 * Return VORTEX_PLUGIN_OK, or any other value to make the script raise an error.
 */
typedef int (*VortexBindingFn)(void* userdata, const char* input, char* output, size_t capacity);

typedef struct VortexHostApi {
    uint32_t abiVersion;
    void* hostContext; /* pass back unchanged to the functions below */

    /*
     * Registers a binding named name (must start with "vortex.") that requires capability
     * (empty string for none). Returns VORTEX_PLUGIN_OK, or VORTEX_PLUGIN_ERROR if the name is
     * invalid. Bindings become visible to scripts loaded after registration.
     */
    int (*registerBinding)(void* hostContext, const char* name, const char* capability,
                           VortexBindingFn fn, void* userdata);

    void (*log)(void* hostContext, VortexLogLevel level, const char* message);
} VortexHostApi;

typedef struct VortexPluginInfo {
    uint32_t abiVersion; /* the plugin sets this to VORTEX_PLUGIN_ABI_VERSION */
    const char* name;    /* static string owned by the plugin */
    const char* version; /* static string owned by the plugin */
} VortexPluginInfo;

/* Required export. Called once after the DLL loads. */
typedef int (*VortexPluginInitFn)(const VortexHostApi* host, VortexPluginInfo* info);

/* Optional export. Called before the DLL is unloaded. */
typedef void (*VortexPluginShutdownFn)(void);

#define VORTEX_PLUGIN_INIT_SYMBOL "vortex_plugin_init"
#define VORTEX_PLUGIN_SHUTDOWN_SYMBOL "vortex_plugin_shutdown"

#ifdef __cplusplus
}
#endif

#endif /* VORTEX_PLUGIN_API_H */
