#pragma once

// Mount points (docs/architecture/assets.md#mount-points-and-files): the schemes of virtual paths map to
// directories and pack files, and all asset IO reads through them.
//
//   MountTable mounts{platform.fileSystem()};
//   (void)mounts.mount("assets", "C:/Games/Hunt/assets");
//   mounts.resolve("assets://sprites/hero.png");    // "C:/Games/Hunt/assets/sprites/hero.png"
//   mounts.readFile("assets://sprites/hero.png");   // its bytes
//   mounts.resolve("assets://../save.dat");          // InvalidArgument: ".." cannot leave the mount
//
// A scheme has one or more sources, each a directory or a pack (ADR-0035): an export mounts "assets.tpak",
// and a game with mods mounts the "mods" folder over it. Reading looks through the sources from the last
// mounted to the first and takes the first that has the file; writing goes to the last mounted directory.
//
//   (void)mounts.mountPack("assets", "C:/Games/Hunt/assets.tpak");
//   (void)mounts.mountOver("assets", "C:/Games/Hunt/mods");
//   mounts.readFile("assets://sprites/hero.png");   // mods/sprites/hero.png if it exists, else the pack's
//
// A virtual path is "<scheme>://<relative path>". The relative path uses '/' ('\' counts as '/' too) and
// every component is a name: empty components, "." and ".." are rejected rather than collapsed, so each
// file has one spelling and one AssetId. ':' is rejected after the scheme, so no drive letter or Windows
// stream name reaches the file system.

#include <teserra/assets/pack_file.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/file_system.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

/// Maps the schemes of virtual paths ("assets", "engine") to directories and pack files, and reads files
/// through them. Move-only, since it owns its packs. Not thread-safe: asset loading is single-threaded in v1,
/// and even reading a pack moves its file.
class MountTable {
public:
    /// Reads through `fileSystem`, which must outlive the table.
    explicit MountTable(platform::FileSystem& fileSystem) noexcept
        : m_fileSystem(&fileSystem) {}

    /// Makes virtual paths "<scheme>://..." refer to files under `directory`. The scheme is a letter followed
    /// by letters, digits, '-' or '_'; it is case-insensitive and stored lowercase. `directory` is a path of
    /// the file system, used as given: '\' becomes '/' and a trailing separator is dropped. Whether it
    /// exists is not checked.
    ///
    /// Errors: InvalidArgument (the scheme is not valid, or `directory` is empty), AlreadyExists (the scheme
    /// is mounted already; unmount() it first).
    [[nodiscard]] Result<void> mount(std::string_view scheme, std::string_view directory);

    /// Makes virtual paths "<scheme>://..." refer to the entries of the pack file at `packPath` (a path of
    /// the file system, see pack_file.hpp), which is opened now and stays open while it is mounted. The
    /// scheme is checked as by mount().
    ///
    /// Errors: InvalidArgument (the scheme is not valid), AlreadyExists (the scheme is mounted already), and
    /// those of PackFile::open().
    [[nodiscard]] Result<void> mountPack(std::string_view scheme, std::string_view packPath);

    /// Adds `directory` as a source of `scheme` that is read before the sources mounted so far, as mod files
    /// over a game's pack; it becomes the directory that writeFile() writes to. Mounts the scheme if it is
    /// not mounted. `directory` is used as mount() uses it.
    ///
    /// Errors: InvalidArgument (the scheme is not valid, or `directory` is empty).
    [[nodiscard]] Result<void> mountOver(std::string_view scheme, std::string_view directory);

    /// Adds the pack file at `packPath` as a source of `scheme` that is read before the sources mounted so
    /// far, as a patch over a game's pack. Mounts the scheme if it is not mounted.
    ///
    /// Errors: InvalidArgument (the scheme is not valid), and those of PackFile::open().
    [[nodiscard]] Result<void> mountPackOver(std::string_view scheme, std::string_view packPath);

    /// Removes the mount of `scheme` with all its sources, closing its packs; false if it was not mounted.
    bool unmount(std::string_view scheme) noexcept;

    /// Whether anything is mounted for `scheme`.
    [[nodiscard]] bool isMounted(std::string_view scheme) const noexcept;

    /// The directory that writeFile() writes to for `scheme`: the last mounted directory among its sources,
    /// or std::nullopt when the scheme is not mounted or has only packs.
    [[nodiscard]] std::optional<std::string_view> directory(std::string_view scheme) const noexcept;

    /// The file system path of `virtualPath` in directory() of its scheme: that directory, '/', and the
    /// relative path. With several sources, readFile() may read the file from another one.
    ///
    /// Errors: InvalidArgument (`virtualPath` has no "<scheme>://", or its relative path is empty, has an
    /// empty, "." or ".." component, or contains ':'), NotFound (nothing is mounted for the scheme),
    /// Unsupported (the scheme has only packs, so no file system path).
    [[nodiscard]] Result<std::string> resolve(std::string_view virtualPath) const;

    /// The whole content of the file at `virtualPath`, from the last mounted source of its scheme that has
    /// it: a pack that lists it, or a directory where it exists. The first mounted source, when it is a
    /// directory, is read whether or not the file exists there, so a scheme of one directory reports the
    /// file system's error. Its errors name the virtual path: those of resolve() for the path, NotFound when
    /// no source has the file, and those of FileSystem::readFile() and PackFile::read().
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view virtualPath) const;

    /// Replaces the content of the file at `virtualPath` with `bytes`: resolve(), then
    /// FileSystem::writeFile(), which writes `<file>.tmp` first and replaces the file with it. The mount's
    /// directory must exist; packs are never written. Its errors name the virtual path. Writing is for
    /// mounts the game owns, such as "user" (docs/architecture/ assets.md#save-data); nothing stops a write
    /// into "assets", but nothing in the engine does it.
    [[nodiscard]] Result<void> writeFile(std::string_view virtualPath,
                                         std::span<const std::byte> bytes) const;

    /// When the file at `virtualPath` was last written and its size, from the source readFile() would read
    /// it from: FileSystem::stamp() of a directory's file, or of a pack with the entry's size, so a changed
    /// pack is seen. Its errors name the virtual path, as readFile()'s do.
    [[nodiscard]] Result<platform::FileStamp> stamp(std::string_view virtualPath) const;

    /// The file system the table reads through.
    [[nodiscard]] platform::FileSystem& fileSystem() const noexcept { return *m_fileSystem; }

    /// Number of mounted schemes.
    [[nodiscard]] usize size() const noexcept { return m_mounts.size(); }

private:
    // A directory, or a pack when `pack` is set; `path` is the directory or the pack's file.
    struct Source {
        std::string path;
        // Owned through a pointer so that the const reads can read it: reading a pack moves its file.
        std::unique_ptr<PackFile> pack;
    };
    struct Mount {
        std::string scheme; // lowercase
        // In the order they were mounted: the last one is read first.
        std::vector<Source> sources;
    };
    // Where a virtual path's file is: the source that has it and its relative path ('/' separators).
    struct Located {
        const Source* source = nullptr;
        std::string relative;
    };

    [[nodiscard]] const Mount* find(std::string_view scheme) const noexcept;
    [[nodiscard]] Mount* find(std::string_view scheme) noexcept;
    // The mount of `scheme` that a new `source` joins, nullptr if the scheme is not mounted. Errors:
    // InvalidArgument (the scheme is not valid), AlreadyExists (`fresh` and the scheme is mounted).
    [[nodiscard]] Result<Mount*> mountFor(std::string_view scheme, std::string_view source, bool fresh);
    // Adds `source` to `mounted`, read before its other sources, or to a new mount of `scheme`.
    void addSource(Mount* mounted, std::string_view scheme, Source source);
    [[nodiscard]] Result<void> addDirectory(std::string_view scheme, std::string_view directory, bool fresh);
    [[nodiscard]] Result<void> addPack(std::string_view scheme, std::string_view packPath, bool fresh);
    // The mount of `scheme`, the scheme of `virtualPath`. Errors: NotFound (nothing is mounted for it).
    [[nodiscard]] Result<const Mount*> mountOf(std::string_view virtualPath, std::string_view scheme) const;
    // The source of the file at `virtualPath`: the last mounted one that has it.
    [[nodiscard]] Result<Located> locate(std::string_view virtualPath) const;

    platform::FileSystem* m_fileSystem;
    // A handful of mounts: a linear search beats a map.
    std::vector<Mount> m_mounts;
};

/// `relative` resolved against the directory of the virtual path `base`, for files that name other files
/// (a map its tilesets, a sprite sheet its texture): ("assets://maps/a.tmj", "../tiles/t.png") gives
/// "assets://tiles/t.png". "." and ".." are collapsed and `\` counts as `/`; a `relative` with a scheme is
/// returned as it is. Errors: InvalidData when ".." leaves the root of the mount point.
[[nodiscard]] Result<std::string> resolveRelativePath(std::string_view base, std::string_view relative);

} // namespace teserra::assets
