// The POSIX part of setEnvironmentVariable(): setenv, which every library in the process reads through the
// same C library.

#include <teserra/core/assert.hpp>

#include "common/environment_os.hpp"

#include <cerrno>
#include <cstdlib>
#include <string>
#include <system_error>

namespace teserra::platform {

Result<void> setEnvironmentVariable(std::string_view name, std::string_view value) {
    TESERRA_ASSERT(!name.empty() &&
                       name.find_first_of(std::string_view{"=\0", 2}) == std::string_view::npos &&
                       value.find('\0') == std::string_view::npos,
                   "Invalid environment variable '{}'", name);
    if (setenv(std::string(name).c_str(), std::string(value).c_str(), 1) != 0) {
        return fail(ErrorCode::IoFailure, Module::Platform, "Cannot set the environment variable '{}': {}",
                    name, std::generic_category().message(errno));
    }
    return {};
}

} // namespace teserra::platform
