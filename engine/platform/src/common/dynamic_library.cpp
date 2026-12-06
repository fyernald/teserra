// The OS-independent part of DynamicLibrary: argument checks, ownership and moving. Loading, looking up and
// unloading are in src/windows and src/posix (dynamic_library_os.hpp).

#include <teserra/platform/dynamic_library.hpp>

#include "common/file_system_paths.hpp"
#include "dynamic_library_os.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

namespace teserra::platform {

DynamicLibrary::~DynamicLibrary() {
    close();
}

DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept
    : m_handle(std::exchange(other.m_handle, nullptr)), m_path(std::move(other.m_path)) {
    other.m_path.clear();
}

DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept {
    if (this != &other) {
        close();
        m_handle = std::exchange(other.m_handle, nullptr);
        m_path = std::move(other.m_path);
        other.m_path.clear();
    }
    return *this;
}

Result<DynamicLibrary> DynamicLibrary::open(std::string_view path) {
    TESERRA_TRY_ASSIGN(const std::filesystem::path file, toPath(path));
    TESERRA_TRY_ASSIGN(void* const handle, openLibrary(file, path));
    return DynamicLibrary(handle, std::string(path));
}

Result<void*> DynamicLibrary::symbol(std::string_view name) const {
    if (m_handle == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Platform,
                    "Cannot look up the symbol '{}': the library is not open", name);
    }
    if (name.empty() || std::ranges::find(name, '\0') != name.end()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform,
                    "Cannot look up a symbol in '{}': the name is empty or contains a null character",
                    m_path);
    }
    return findSymbol(m_handle, std::string(name), m_path);
}

void DynamicLibrary::close() noexcept {
    if (m_handle != nullptr) {
        closeLibrary(m_handle);
        m_handle = nullptr;
    }
    m_path.clear();
}

} // namespace teserra::platform
