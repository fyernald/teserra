#pragma once

// Loading a shared library at run time (#134, docs/architecture/platform-abstraction.md#interfaces): the
// primitive for plugins and for hot reloading C++ code. The handle is a plain pointer, so no OS header
// reaches this one.

#include <teserra/core/result.hpp>

#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace teserra::platform {

/// A shared library (a DLL on Windows, a shared object on Linux) that stays loaded for as long as this
/// object lives. Moving it hands the library over; the moved-from object is closed.
///
/// Not thread-safe: use one object from one thread at a time. A pointer from symbol() is valid only until
/// the library is closed, so keep the object for as long as the pointer is used.
class DynamicLibrary {
public:
    /// A library that is not open.
    DynamicLibrary() noexcept = default;

    /// Unloads the library if this object holds one.
    ~DynamicLibrary();

    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;
    /// Takes the library of `other`, which is left empty.
    DynamicLibrary(DynamicLibrary&& other) noexcept;
    /// Unloads this library and takes the one of `other`, which is left empty.
    DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;

    /// Loads the library at `path`, a UTF-8 path. Give an absolute path, for example one built from
    /// FileSystem::executableDirectory(): a name without a directory is looked up in the places the OS
    /// searches, which differ between systems and can be changed from outside. The library's own
    /// dependencies are loaded with it.
    ///
    /// Errors: InvalidArgument (`path` is empty or not valid UTF-8), NotFound (neither the library nor
    /// one it needs exists), AccessDenied, InvalidData (the file is not a library this process can load),
    /// IoFailure. Every message names the path.
    [[nodiscard]] static Result<DynamicLibrary> open(std::string_view path);

    /// Whether this object holds a loaded library.
    [[nodiscard]] bool isOpen() const noexcept { return m_handle != nullptr; }

    /// The address of the function or variable called `name` in the library. The name is the exported
    /// one: write `extern "C"` for a function whose name must not be decorated.
    ///
    /// Errors: InvalidArgument (the library is not open, or `name` is empty or contains a null
    /// character), NotFound (the library has no such symbol), IoFailure.
    [[nodiscard]] Result<void*> symbol(std::string_view name) const;

    /// The function called `name`, as a pointer to a function of type `Function`, for example
    /// `library.function<int(int, int)>("add")`. The type is not checked: a wrong one is undefined
    /// behavior when the function is called, as with any C interface.
    template <typename Function>
        requires std::is_function_v<Function>
    [[nodiscard]] Result<Function*> function(std::string_view name) const {
        TESERRA_TRY_ASSIGN(void* const address, symbol(name));
        return reinterpret_cast<Function*>(address);
    }

private:
    DynamicLibrary(void* handle, std::string path) noexcept
        : m_handle(handle), m_path(std::move(path)) {}

    void close() noexcept;

    void* m_handle = nullptr; // HMODULE on Windows, the dlopen() handle elsewhere
    std::string m_path;       // as given to open(), for error messages
};

} // namespace teserra::platform
