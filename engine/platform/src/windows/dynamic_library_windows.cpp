// The Windows part of DynamicLibrary: LoadLibraryW, GetProcAddress and FreeLibrary. Wide strings stay in this
// file; the API sees UTF-8 (ADR-0015).

#include "common/dynamic_library_os.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>

namespace teserra::platform {

Result<void*> openLibrary(const std::filesystem::path& path, std::string_view display) {
    // The OS shows no dialog for a library it cannot load; it fails the call.
    const UINT previousMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    const HMODULE module = LoadLibraryW(path.c_str());
    const DWORD error = GetLastError();
    SetErrorMode(previousMode);
    if (module != nullptr) {
        return static_cast<void*>(module);
    }

    switch (error) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_MOD_NOT_FOUND: // the library, or a library it needs
            return fail(ErrorCode::NotFound, Module::Platform,
                        "Cannot load the library '{}': it or a library it needs was not found", display);
        case ERROR_ACCESS_DENIED:
            return fail(ErrorCode::AccessDenied, Module::Platform,
                        "Cannot load the library '{}': access denied", display);
        case ERROR_BAD_EXE_FORMAT:
            return fail(
                ErrorCode::InvalidData, Module::Platform,
                "Cannot load the library '{}': it is not a library this program can load (for example "
                "one built for another architecture)",
                display);
        default:
            return fail(ErrorCode::IoFailure, Module::Platform,
                        "Cannot load the library '{}': Windows error {}", display, error);
    }
}

Result<void*> findSymbol(void* handle, const std::string& name, std::string_view library) {
    const FARPROC address = GetProcAddress(static_cast<HMODULE>(handle), name.c_str());
    if (address != nullptr) {
        return reinterpret_cast<void*>(address);
    }
    const DWORD error = GetLastError();
    if (error == ERROR_PROC_NOT_FOUND) {
        return fail(ErrorCode::NotFound, Module::Platform, "The library '{}' has no symbol '{}'", library,
                    name);
    }
    return fail(ErrorCode::IoFailure, Module::Platform,
                "Cannot look up the symbol '{}' in the library '{}': Windows error {}", name, library, error);
}

void closeLibrary(void* handle) noexcept {
    FreeLibrary(static_cast<HMODULE>(handle));
}

} // namespace teserra::platform
