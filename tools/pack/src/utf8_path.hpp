#pragma once

// UTF-8 text to and from std::filesystem::path for teserra_pack: the command line, pack entries and messages
// are UTF-8, while a path built from a std::string would use the ANSI code page on Windows.

#include <filesystem>
#include <string>
#include <string_view>

namespace teserra::pack {

/// The path that the UTF-8 text `text` names.
[[nodiscard]] inline std::filesystem::path pathFromUtf8(std::string_view text) {
    return {std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size())};
}

/// `path` as UTF-8 text with '/' separators.
[[nodiscard]] inline std::string utf8FromPath(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace teserra::pack
