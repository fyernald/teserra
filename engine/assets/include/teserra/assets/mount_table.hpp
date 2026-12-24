#pragma once

// Mount points (docs/architecture/assets.md#mount-points-and-files): the schemes of virtual paths map to
// directories, and all asset IO reads through them.
//
//   MountTable mounts{platform.fileSystem()};
//   (void)mounts.mount("assets", "C:/Games/Hunt/assets");
//   mounts.resolve("assets://sprites/hero.png");    // "C:/Games/Hunt/assets/sprites/hero.png"
//   mounts.readFile("assets://sprites/hero.png");   // its bytes
//   mounts.openRead("assets://music/cave.ogg");     // a reader of parts of it (streamed music)
//   mounts.resolve("assets://../save.dat");          // InvalidArgument: ".." cannot leave the mount
//
// A mount point has an ordered list of sources, each a directory or a pack file (ADR-0035). Reads look
// through them from the last one added to the first, so a directory added over a pack replaces its files:
//
//   (void)mounts.mountPack("assets", "C:/Games/Hunt/assets.tpak");
//   (void)mounts.overlay("assets", "C:/Games/Hunt/mods");    // mods/hero.png wins over the pack's hero.png
//
// A virtual path is "<scheme>://<relative path>". The relative path uses '/' ('\' counts as '/' too) and
// every component is a name: empty components, "." and ".." are rejected rather than collapsed, so each
// file has one spelling and one AssetId. ':' is rejected after the scheme, so no drive letter or Windows
// stream name reaches the file system.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/file_system.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

namespace detail {
class MountSource;
} // namespace detail

/// Maps the schemes of virtual paths ("assets", "engine") to directories and pack files and reads files
/// through them. Move-only. Not thread-safe: asset loading is single-threaded in v1.
class MountTable {
public:
    /// Reads through `fileSystem`, which must outlive the table.
    explicit MountTable(platform::FileSystem& fileSystem) noexcept;
    ~MountTable();
    /// Moves the mounts; the moved-from table has none.
    MountTable(MountTable&&) noexcept;
    /// Moves the mounts; the moved-from table has none.
    MountTable& operator=(MountTable&&) noexcept;
    MountTable(const MountTable&) = delete;
    MountTable& operator=(const MountTable&) = delete;

    /// Makes virtual paths "<scheme>://..." refer to files under `directory`. The scheme is a letter followed
    /// by letters, digits, '-' or '_'; it is case-insensitive and stored lowercase. `directory` is a path of
    /// the file system, used as given: '\' becomes '/' and a trailing separator is dropped. Whether it
    /// exists is not checked.
    ///
    /// Errors: InvalidArgument (the scheme is not valid, or `directory` is empty), AlreadyExists (the scheme
    /// is mounted already; unmount() it first).
    [[nodiscard]] Result<void> mount(std::string_view scheme, std::string_view directory);

    /// Makes virtual paths "<scheme>://..." refer to the files of the pack at `packPath` of the file system,
    /// which is opened and kept open until the scheme is unmounted. The scheme is checked as in mount().
    ///
    /// Errors: InvalidArgument (the scheme is not valid), AlreadyExists (the scheme is mounted already), and
    /// those of PackFile::open().
    [[nodiscard]] Result<void> mountPack(std::string_view scheme, std::string_view packPath);

    /// Adds `directory` as a source of `scheme` that is asked before the ones it has: a file there replaces
    /// the file of the same path below, and a new path adds a file. `directory` is used as in mount().
    ///
    /// Errors: InvalidArgument (`directory` is empty), NotFound (nothing is mounted for `scheme`).
    [[nodiscard]] Result<void> overlay(std::string_view scheme, std::string_view directory);

    /// Removes the mount of `scheme`, with all its sources; false if it was not mounted.
    bool unmount(std::string_view scheme) noexcept;

    /// Whether anything is mounted for `scheme`.
    [[nodiscard]] bool isMounted(std::string_view scheme) const noexcept;

    /// The directory that writeFile() writes `scheme`'s files to: the one added last of its directory
    /// sources, or std::nullopt when `scheme` is not mounted or has only packs.
    [[nodiscard]] std::optional<std::string_view> directory(std::string_view scheme) const noexcept;

    /// The file system path of `virtualPath`: the directory of the directory source that has the file, or of
    /// the one writeFile() writes to when none has, then '/' and the relative path. Packs have no paths, so
    /// the file of a pack is not found here.
    ///
    /// Errors: InvalidArgument (`virtualPath` has no "<scheme>://", or its relative path is empty, has an
    /// empty, "." or ".." component, or contains ':'), NotFound (nothing is mounted for the scheme, or it
    /// has no directory source).
    [[nodiscard]] Result<std::string> resolve(std::string_view virtualPath) const;

    /// The whole content of the file at `virtualPath`, from the source asked first that has it. Its errors
    /// name the virtual path; when no source has the file, the error is the one of the source added first.
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view virtualPath) const;

    /// The file at `virtualPath` opened for reads at any offset, from the source asked first that has it.
    /// For files read in parts while they are used, such as music streamed from disk (ADR-0040). A pack
    /// entry is read from the pack's file when it is stored as it is, and from memory when it is compressed.
    /// Its errors name the virtual path; when no source has the file, the error is the one of the source
    /// added first.
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view virtualPath) const;

    /// Replaces the content of the file at `virtualPath` with `bytes` in directory():
    /// FileSystem::writeFile(), which writes `<file>.tmp` first and replaces the file with it. The directory
    /// must exist. Its errors name the virtual path. Writing is for mounts the game owns, such as "user"
    /// (docs/architecture/assets.md#save-data); nothing stops a write into "assets", but nothing in the
    /// engine does it.
    ///
    /// Errors: those of resolve(), whose NotFound for a scheme without a directory means a pack cannot be
    /// written to.
    [[nodiscard]] Result<void> writeFile(std::string_view virtualPath,
                                         std::span<const std::byte> bytes) const;

    /// When the file at `virtualPath` was last written and its size, from the source asked first that has it.
    /// The entry of a pack has the pack's time and the entry's size. Its errors name the virtual path.
    [[nodiscard]] Result<platform::FileStamp> stamp(std::string_view virtualPath) const;

    /// The file system the table reads through.
    [[nodiscard]] platform::FileSystem& fileSystem() const noexcept { return *m_fileSystem; }

    /// Number of mounted schemes.
    [[nodiscard]] usize size() const noexcept { return m_mounts.size(); }

private:
    struct Mount {
        std::string scheme; // lowercase
        // The first is asked last.
        std::vector<std::unique_ptr<detail::MountSource>> sources;
    };

    // The mount of a virtual path and the path below it, with '/' separators.
    struct Location {
        const Mount* mount;
        std::string relative;
    };

    [[nodiscard]] const Mount* find(std::string_view scheme) const noexcept;
    [[nodiscard]] Mount* find(std::string_view scheme) noexcept;
    [[nodiscard]] Result<Location> locate(std::string_view virtualPath) const;

    // Files are read by several threads at a time (AssetRegistry::loadAsync()), and the mounts change alone.
    // A table that is moved leaves its lock behind: nothing may read through it then.
    struct Lock {
        Lock() = default;
        ~Lock() = default;
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;
        Lock(Lock&& /*other*/) noexcept {}
        Lock& operator=(Lock&& /*other*/) noexcept { return *this; }

        std::shared_mutex mutex;
    };

    platform::FileSystem* m_fileSystem;
    mutable Lock m_lock;
    // A handful of mounts: a linear search beats a map.
    std::vector<Mount> m_mounts;
};

/// `relative` resolved against the directory of the virtual path `base`, for files that name other files
/// (a map its tilesets, a sprite sheet its texture): ("assets://maps/a.tmj", "../tiles/t.png") gives
/// "assets://tiles/t.png". "." and ".." are collapsed and `\` counts as `/`; a `relative` with a scheme is
/// returned as it is. Errors: InvalidData when ".." leaves the root of the mount point.
[[nodiscard]] Result<std::string> resolveRelativePath(std::string_view base, std::string_view relative);

} // namespace teserra::assets
