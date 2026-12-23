// The Windows part of setEnvironmentVariable(): SetEnvironmentVariableW sets the process's own environment
// block, which a library loaded afterwards copies into its C runtime when it starts. Wide strings stay in
// this file; the API sees UTF-8 (ADR-0015).

#include <teserra/core/assert.hpp>

#include "common/environment_os.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>

#include <cstdlib>
#include <string>

namespace teserra::platform {

namespace {

// `text` (UTF-8) as UTF-16, or empty if it does not convert.
[[nodiscard]] std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length > 0 ? length : 0), L'\0');
    if (length > 0) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                            wide.data(), length);
    }
    return wide;
}

} // namespace

Result<void> setEnvironmentVariable(std::string_view name, std::string_view value) {
    TESERRA_ASSERT(!name.empty() &&
                       name.find_first_of(std::string_view{"=\0", 2}) == std::string_view::npos &&
                       value.find('\0') == std::string_view::npos,
                   "Invalid environment variable '{}'", name);
    const std::wstring wideName = widen(name);
    const std::wstring wideValue = widen(value);
    if (wideName.empty() || (wideValue.empty() && !value.empty())) {
        return fail(ErrorCode::IoFailure, Module::Platform,
                    "Cannot set the environment variable '{}': it is not valid UTF-8", name);
    }
    if (const errno_t error = _wputenv_s(wideName.c_str(), wideValue.c_str()); error != 0) {
        return fail(ErrorCode::IoFailure, Module::Platform,
                    "Cannot set the environment variable '{}': error {}", name, error);
    }
    return {};
}

} // namespace teserra::platform
