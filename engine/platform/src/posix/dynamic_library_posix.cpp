// The POSIX part of DynamicLibrary (Linux): dlopen, dlsym and dlclose. POSIX paths are bytes, which the API
// reads as UTF-8 (ADR-0015).

#include "common/dynamic_library_os.hpp"
#include <dlfcn.h>

#include <system_error>

namespace teserra::platform {

namespace {

// The text of the last dl* error, which the C library keeps per thread, or a fallback if it has none.
[[nodiscard]] std::string lastError() {
    const char* const text = dlerror();
    return text != nullptr ? text : "unknown error";
}

} // namespace

Result<void*> openLibrary(const std::filesystem::path& path, std::string_view display) {
    // RTLD_NOW reports an unresolved symbol here instead of when the program first calls it; RTLD_LOCAL keeps
    // the library's symbols from satisfying the next library's references.
    void* const handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle != nullptr) {
        return handle;
    }
    const std::string reason = lastError();

    // dlopen() only reports a message, so a missing file is told apart by looking for it. A name without a
    // directory is searched for by the C library and is not a path to look for.
    std::error_code error;
    if (path.has_parent_path() && !std::filesystem::exists(path, error) && !error) {
        return fail(ErrorCode::NotFound, Module::Platform, "Cannot load the library '{}': it does not exist",
                    display);
    }
    return fail(ErrorCode::IoFailure, Module::Platform, "Cannot load the library '{}': {}", display, reason);
}

Result<void*> findSymbol(void* handle, const std::string& name, std::string_view library) {
    // dlsym() can return a null symbol, so only dlerror() tells a failure; clear it before the call.
    static_cast<void>(dlerror());
    void* const address = dlsym(handle, name.c_str());
    if (const char* const text = dlerror(); text != nullptr) {
        return fail(ErrorCode::NotFound, Module::Platform, "The library '{}' has no symbol '{}': {}", library,
                    name, text);
    }
    return address;
}

void closeLibrary(void* handle) noexcept {
    dlclose(handle);
}

} // namespace teserra::platform
