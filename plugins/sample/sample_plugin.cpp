// Sample plugin: registers vortex.sample.echo, which returns its argument with a prefix.
// Build target: vortex_sample_plugin (Windows). The DLL is copied to <exe folder>/plugins/.
#include "vortex/plugin_api.h"

#include <stdio.h>

static const char kName[] = "sample";
static const char kVersion[] = "0.1.0";

static int echo(void* userdata, const char* input, char* output, size_t capacity) {
    (void)userdata;
    snprintf(output, capacity, "sample echo: %s", input);
    return VORTEX_PLUGIN_OK;
}

extern "C" {

VORTEX_PLUGIN_EXPORT int vortex_plugin_init(const VortexHostApi* host, VortexPluginInfo* info) {
    if (!host || !info || host->abiVersion != VORTEX_PLUGIN_ABI_VERSION) {
        return VORTEX_PLUGIN_ERROR;
    }
    info->abiVersion = VORTEX_PLUGIN_ABI_VERSION;
    info->name = kName;
    info->version = kVersion;

    host->log(host->hostContext, VORTEX_LOG_INFO, "sample plugin ready");
    return host->registerBinding(host->hostContext, "vortex.sample.echo", "sample", echo, nullptr);
}

}  // extern "C"
