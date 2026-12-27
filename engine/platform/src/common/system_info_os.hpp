#pragma once

// What each OS tells about the machine (#575). systemInfo() calls readSystemInfo() once; the parsers are
// portable so that their tests run on every OS.

#include <teserra/core/types.hpp>
#include <teserra/platform/system_info.hpp>

#include <string>
#include <string_view>

namespace teserra::platform::detail {

/// The facts the OS has, implemented in src/windows and src/linux. May leave `logicalCores` 0, which
/// systemInfo() then fills from std::thread::hardware_concurrency().
[[nodiscard]] SystemInfo readSystemInfo();

/// The memory the program uses now, in bytes, implemented in src/windows and src/linux; 0 if unknown.
[[nodiscard]] u64 readProcessMemoryBytes();

/// The resident pages of the text of /proc/self/statm (its second number) times `pageBytes`; 0 if the text
/// has no second number.
[[nodiscard]] u64 parseStatmResidentBytes(std::string_view text, u64 pageBytes);

/// `text` with every run of whitespace turned into one space and no whitespace at the ends.
[[nodiscard]] std::string collapseSpaces(std::string_view text);

/// The name of the distribution in the text of /etc/os-release: PRETTY_NAME, else NAME and VERSION, without
/// quotes; empty if it has neither.
[[nodiscard]] std::string parseOsRelease(std::string_view text);

/// The processor's name in the text of /proc/cpuinfo: the first "model name", else "Hardware", else "Model";
/// empty if it has none.
[[nodiscard]] std::string parseCpuModel(std::string_view text);

/// MemTotal of the text of /proc/meminfo in bytes, 0 if it is missing or not a number.
[[nodiscard]] u64 parseMemTotalBytes(std::string_view text);

} // namespace teserra::platform::detail
