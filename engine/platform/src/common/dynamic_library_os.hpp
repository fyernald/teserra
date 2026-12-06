#pragma once

// What DynamicLibrary needs from the OS: three calls, implemented in src/windows and src/posix. The shared
// part (src/common/dynamic_library.cpp) checks the arguments and builds the messages around them.

#include <teserra/core/result.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace teserra::platform {

/// Loads the library at `path` and returns its handle. `display` is the path as the caller wrote it, for
/// error messages.
[[nodiscard]] Result<void*> openLibrary(const std::filesystem::path& path, std::string_view display);

/// The address of `name` (null-terminated) in the library `handle`. `library` is the path the library was
/// opened with, for error messages.
[[nodiscard]] Result<void*> findSymbol(void* handle, const std::string& name, std::string_view library);

/// Unloads the library `handle`.
void closeLibrary(void* handle) noexcept;

} // namespace teserra::platform
