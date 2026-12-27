#pragma once

// File access (docs/architecture/platform-abstraction.md#interfaces, ADR-0015). Paths are UTF-8 strings
// at the API on every OS; std::filesystem::path is only used inside the platform layer.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::platform {

/// When a file was last written and how large it is: a change in either means the file changed, which is
/// how asset hot reload notices edits (docs/architecture/assets.md#hot-reload). The time is in nanoseconds
/// since an epoch of the file system's choosing, so stamps are only compared with each other.
struct FileStamp {
    /// When the file was last written, in nanoseconds since an epoch of the file system's choosing.
    i64 modified = 0;
    /// The size of the file in bytes.
    u64 size = 0;

    /// Whether the time and the size are equal.
    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

/// What is in a directory, from FileSystem::listDirectory().
struct DirectoryEntry {
    /// The name of the file or directory, without the directory's path.
    std::string name;
    /// Whether it is a directory.
    bool directory = false;
    /// When a file was last written and its size; zero for a directory.
    FileStamp stamp{};

    /// Whether every member is equal.
    friend bool operator==(const DirectoryEntry&, const DirectoryEntry&) = default;
};

/// A file opened for reading at any offset, from FileSystem::openRead(): reads part of a file without reading
/// the whole of it, as a pack file reads one of its entries (ADR-0035). The file stays open until the object
/// is destroyed. Not thread-safe: one thread reads it at a time.
class FileReader {
public:
    virtual ~FileReader() = default;

    /// The size of the file in bytes when it was opened.
    [[nodiscard]] virtual u64 size() const noexcept = 0;

    /// Fills `bytes` with the bytes of the file from `offset` on.
    ///
    /// Errors: InvalidArgument (the range ends after size()), IoFailure (reading failed, for example because
    /// the file became shorter).
    [[nodiscard]] virtual Result<void> read(u64 offset, std::span<std::byte> bytes) = 0;

protected:
    FileReader() = default;
    /// Copies an implementation's base; protected, so that a FileReader is never copied apart from one.
    FileReader(const FileReader&) = default;
    /// Copies an implementation's base, as the copy constructor does.
    FileReader& operator=(const FileReader&) = default;
    /// Moves an implementation's base, as the copy constructor copies it.
    FileReader(FileReader&&) = default;
    /// Moves an implementation's base, as the copy constructor copies it.
    FileReader& operator=(FileReader&&) = default;
};

/// Reads and writes whole files and finds the directories a game uses.
///
/// Paths are UTF-8. Components are separated by `/` (on Windows `\` works too); a relative path is
/// relative to the current working directory, so build paths from executableDirectory() or
/// userDataDirectory() instead. Every error message names the path.
class FileSystem {
public:
    virtual ~FileSystem() = default;

    /// The whole content of the file at `path`.
    ///
    /// Errors: NotFound (the file does not exist), AccessDenied, InvalidArgument (`path` is empty, not
    /// valid UTF-8 or a directory), IoFailure (reading failed).
    [[nodiscard]] virtual Result<std::vector<std::byte>> readFile(std::string_view path) = 0;

    /// Opens the file at `path` for reads at any offset. The reader keeps the file open, and its error
    /// messages name the path.
    ///
    /// Errors: as readFile().
    [[nodiscard]] virtual Result<std::unique_ptr<FileReader>> openRead(std::string_view path) = 0;

    /// Replaces the content of the file at `path` with `bytes`, creating the file if needed. The parent
    /// directory must exist. The bytes are written to `<path>.tmp` first, which then replaces the file, so
    /// a crash during the write leaves the previous content.
    ///
    /// Errors: NotFound (the parent directory does not exist), AccessDenied, InvalidArgument (`path` is
    /// empty, not valid UTF-8 or a directory), IoFailure (writing failed, e.g. the disk is full).
    [[nodiscard]] virtual Result<void> writeFile(std::string_view path, std::span<const std::byte> bytes) = 0;

    /// Removes the file at `path`.
    ///
    /// Errors: NotFound (the file does not exist), AccessDenied, InvalidArgument (`path` is empty, not valid
    /// UTF-8 or a directory), IoFailure.
    [[nodiscard]] virtual Result<void> removeFile(std::string_view path) = 0;

    /// Whether a file or directory exists at `path`. False for paths that cannot be checked, such as an
    /// empty path or invalid UTF-8.
    [[nodiscard]] virtual bool exists(std::string_view path) = 0;

    /// The last write time and size of the file at `path`.
    ///
    /// Errors: NotFound (the file does not exist), AccessDenied, InvalidArgument (`path` is empty, not valid
    /// UTF-8 or a directory), IoFailure.
    [[nodiscard]] virtual Result<FileStamp> stamp(std::string_view path) = 0;

    /// The files and directories in the directory at `path`, the directories first, each part sorted by
    /// name (byte by byte). Links count as what they point to; entries that cannot be read are left out.
    ///
    /// Errors: NotFound (the directory does not exist), AccessDenied, InvalidArgument (`path` is empty, not
    /// valid UTF-8 or a file), IoFailure.
    [[nodiscard]] virtual Result<std::vector<DirectoryEntry>> listDirectory(std::string_view path) = 0;

    /// The absolute directory of the running executable, with `/` separators and no trailing separator.
    [[nodiscard]] virtual Result<std::string> executableDirectory() = 0;

    /// The absolute directory where the game `appName` keeps saves and settings for the current user,
    /// with `/` separators and no trailing separator; created if it does not exist. On Windows it is
    /// `%APPDATA%\<appName>`.
    ///
    /// Errors: InvalidArgument (`appName` is empty, `.` or `..`, or contains a separator, a control
    /// character or one of `:*?"<>|`, or ends with a dot or a space), AccessDenied, IoFailure.
    [[nodiscard]] virtual Result<std::string> userDataDirectory(std::string_view appName) = 0;

protected:
    FileSystem() = default;
    /// Copies an implementation's base; protected, so that a FileSystem is never copied apart from one.
    FileSystem(const FileSystem&) = default;
    /// Copies an implementation's base, as the copy constructor does.
    FileSystem& operator=(const FileSystem&) = default;
    /// Moves an implementation's base, as the copy constructor copies it.
    FileSystem(FileSystem&&) = default;
    /// Moves an implementation's base, as the copy constructor copies it.
    FileSystem& operator=(FileSystem&&) = default;
};

/// The operating system's file system. Stateless and thread-safe; Platform::fileSystem() returns one, and
/// code without a Platform (tools, tests) can create its own.
class NativeFileSystem final : public FileSystem {
public:
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view path) override;
    [[nodiscard]] Result<std::unique_ptr<FileReader>> openRead(std::string_view path) override;
    [[nodiscard]] Result<void> writeFile(std::string_view path, std::span<const std::byte> bytes) override;
    [[nodiscard]] Result<void> removeFile(std::string_view path) override;
    [[nodiscard]] bool exists(std::string_view path) override;
    [[nodiscard]] Result<FileStamp> stamp(std::string_view path) override;
    [[nodiscard]] Result<std::vector<DirectoryEntry>> listDirectory(std::string_view path) override;
    [[nodiscard]] Result<std::string> executableDirectory() override;
    [[nodiscard]] Result<std::string> userDataDirectory(std::string_view appName) override;
};

} // namespace teserra::platform
