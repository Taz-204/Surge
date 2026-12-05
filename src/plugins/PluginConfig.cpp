#include "plugins/PluginConfig.h"

#include <nlohmann/json.hpp>

#include <exception>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#endif

namespace vortex::plugins {

std::vector<std::string> readPluginConfig(const std::string& path, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open plugin config: " + path;
        return {};
    }
    std::stringstream text;
    text << in.rdbuf();

    try {
        const nlohmann::json doc = nlohmann::json::parse(text.str());
        std::vector<std::string> names;
        for (const auto& item : doc.at("plugins")) {
            names.push_back(item.get<std::string>());
        }
        return names;
    } catch (const std::exception& e) {
        err = std::string("bad plugin config: ") + e.what();
        return {};
    }
}

std::string executableDirectory() {
#ifdef _WIN32
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0) {
        return ".";
    }
    return std::filesystem::path(std::wstring(buf, n)).parent_path().string();
#else
    return ".";
#endif
}

}  // namespace vortex::plugins
