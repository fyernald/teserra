#pragma once

// Where the files of a mount point come from (ADR-0035): a directory or a pack file. A mount point has an
// ordered list of sources and asks them from the last one added to the first. Private to the assets module.

#include <teserra/assets/pack_file.hpp>
#include <teserra/core/result.hpp>
#include <teserra/platform/file_system.hpp>

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::assets::detail {

/// One source of the files of a mount point. Paths given to it are relative to the mount point, already
/// checked, with '/' separators. read(), stamp() and openRead() may be called by several threads at a time.
class MountSource {
public:
    virtual ~MountSource() = default;

    /// The content of the file at `relative`. Errors: NotFound when this source has no such file, and the
    /// errors of reading it otherwise.
    [[nodiscard]] virtual Result<std::vector<std::byte>> read(std::string_view relative) = 0;

    /// When the file at `relative` was last written and its size; the errors of read().
    [[nodiscard]] virtual Result<platform::FileStamp> stamp(std::string_view relative) = 0;

    /// The file at `relative` opened for reads at any offset; the errors of read().
    [[nodiscard]] virtual Result<std::unique_ptr<platform::FileReader>>
    openRead(std::string_view relative) = 0;

    /// The directory of a directory source; std::nullopt for a pack.
    [[nodiscard]] virtual std::optional<std::string_view> directory() const noexcept = 0;

    /// The path in the file system of the file at `relative`, whether it exists or not: only a directory
    /// source has one, so it is where a file can be written to. std::nullopt for a pack.
    [[nodiscard]] virtual std::optional<std::string> pathOf(std::string_view relative) const = 0;

protected:
    MountSource() = default;
    MountSource(const MountSource&) = default;
    MountSource& operator=(const MountSource&) = default;
    MountSource(MountSource&&) = default;
    MountSource& operator=(MountSource&&) = default;
};

/// The files below a directory of the file system.
class DirectorySource final : public MountSource {
public:
    /// `directory` has '/' separators and no trailing separator. `fileSystem` must outlive the source.
    DirectorySource(platform::FileSystem& fileSystem, std::string directory)
        : m_fileSystem(&fileSystem), m_directory(std::move(directory)) {}

    [[nodiscard]] Result<std::vector<std::byte>> read(std::string_view relative) override;
    [[nodiscard]] Result<platform::FileStamp> stamp(std::string_view relative) override;
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view relative) override;
    [[nodiscard]] std::optional<std::string_view> directory() const noexcept override { return m_directory; }
    [[nodiscard]] std::optional<std::string> pathOf(std::string_view relative) const override;

private:
    // The path of `relative` below the directory.
    [[nodiscard]] std::string fullPath(std::string_view relative) const;

    platform::FileSystem* m_fileSystem;
    std::string m_directory;
};

/// The entries of an open pack file. The pack is opened again when its file changes, so a pack that is
/// replaced while the game runs is read as it is now, not through the table of the one opened first.
class PackSource final : public MountSource {
public:
    /// `packPath` is the path `pack` was opened from, whose stamp the entries share, and `opened` its stamp
    /// from before it was opened. `fileSystem` must outlive the source.
    PackSource(platform::FileSystem& fileSystem, std::string packPath, platform::FileStamp opened,
               PackFile pack)
        : m_fileSystem(&fileSystem),
          m_packPath(std::move(packPath)),
          m_opened(opened),
          m_pack(std::move(pack)) {}

    [[nodiscard]] Result<std::vector<std::byte>> read(std::string_view relative) override;
    [[nodiscard]] Result<platform::FileStamp> stamp(std::string_view relative) override;
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view relative) override;
    [[nodiscard]] std::optional<std::string_view> directory() const noexcept override { return std::nullopt; }
    [[nodiscard]] std::optional<std::string> pathOf(std::string_view) const override { return std::nullopt; }

private:
    // Opens the pack again when the stamp of its file is not the one it was opened with. Errors: those of
    // FileSystem::stamp() and PackFile::open(); the pack opened before stays, so a later call tries again.
    [[nodiscard]] Result<void> refresh();
    // The entry of `relative`; NotFound when the pack has none.
    [[nodiscard]] Result<const PackEntry*> entryOf(std::string_view relative) const;

    platform::FileSystem* m_fileSystem;
    std::string m_packPath;
    // The pack is read at one position and opened again, so one thread uses it at a time.
    std::mutex m_mutex;
    platform::FileStamp m_opened;
    PackFile m_pack;
};

} // namespace teserra::assets::detail
