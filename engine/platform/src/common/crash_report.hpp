#pragma once

// What the crash handlers of every OS share (#554): the report's file name, made without allocating so that a
// signal handler can make it, and the directory, prepared when the handler is installed.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <filesystem>
#include <span>
#include <string_view>

namespace teserra::platform::detail {

/// Writes "crash-YYYYMMDD-HHMMSS-<processId>.<extension>" (UTC) into `out`, null-terminated, and returns its
/// length without the terminator, or 0 if it does not fit. Allocates nothing and calls nothing, so it is safe
/// in a signal handler.
usize crashReportName(std::span<char> out, i64 unixSeconds, u32 processId,
                      std::string_view extension) noexcept;

/// The id of this process, from the OS (src/windows/crash_handler_windows.cpp,
/// src/linux/crash_handler_linux.cpp).
[[nodiscard]] u32 currentProcessId() noexcept;

/// Creates `directory` if needed and returns it absolute, as the handlers write to it after the working
/// directory may have changed.
[[nodiscard]] Result<std::filesystem::path> prepareCrashDirectory(const std::filesystem::path& directory);

} // namespace teserra::platform::detail
