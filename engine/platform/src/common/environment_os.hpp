#pragma once

// Setting a variable in the process's environment, implemented in src/windows and src/posix. Steam's library
// reads its app id from the environment when it starts (steam_services.cpp).

#include <teserra/core/result.hpp>

#include <string_view>

namespace teserra::platform {

/// Sets the environment variable `name` to `value` for this process and for libraries loaded after the call.
/// Both are UTF-8 without null characters, and `name` is not empty and has no '=' (asserted). Errors:
/// IoFailure, with the OS's reason.
[[nodiscard]] Result<void> setEnvironmentVariable(std::string_view name, std::string_view value);

} // namespace teserra::platform
