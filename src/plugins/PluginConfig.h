#pragma once

#include <string>
#include <vector>

namespace vortex::plugins {

// Reads {"plugins": ["name.dll", ...]}. On failure, returns an empty list and sets err.
std::vector<std::string> readPluginConfig(const std::string& path, std::string& err);

// Folder containing the running executable. Other platforms: the current directory.
std::string executableDirectory();

}  // namespace vortex::plugins
