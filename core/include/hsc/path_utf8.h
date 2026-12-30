#pragma once

#include "plugins/PluginStrings.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace hsc {

// Always use UTF-8 conversion helpers instead of std::filesystem::path::string()
// or std::filesystem::path(std::string), which use the Windows ANSI code page
// and throw std::system_error on characters outside the system code page.
inline std::string PathToUtf8(const std::filesystem::path& path) {
    return PluginStrings::PathToUTF8(path);
}

inline std::filesystem::path PathFromUtf8(std::string_view utf8) {
    return PluginStrings::PathFromUTF8(utf8);
}

inline std::filesystem::path PathFromUtf8OrNative(std::string_view text) {
    return PluginStrings::PathFromUTF8OrNative(text);
}

} // namespace hsc
