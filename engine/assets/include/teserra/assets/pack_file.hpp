#pragma once

// Pack files (ADR-0035, docs/architecture/assets.md#pack-files): the files of one mount point in one `*.tpak`
// archive, for exported games. A pack is written at build time and read through an open file, one entry at a
// time.
//
//   const std::vector<std::byte> hero = ...;
//   const std::array files{assets::PackInput{.path = "sprites/hero.png", .bytes = hero, .compress = false}};
//   TESERRA_TRY_ASSIGN(const std::vector<std::byte> pack, assets::writePack(files));
//   TESERRA_TRY(fileSystem.writeFile("assets.tpak", pack));
//
//   TESERRA_TRY_ASSIGN(assets::PackFile opened, assets::PackFile::open(fileSystem, "assets.tpak"));
//   TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, opened.readFile("sprites/hero.png"));
//
// The layout, little-endian: a 32-byte header (the magic "TPAK", the format version, the entry count, 4
// reserved bytes, then the offset and the size of the table of contents as 64-bit numbers), the entries'
// bytes, each starting on a multiple of kPackAlignment, and the table of contents. The table lists every
// entry, sorted by the bytes of its path: its offset, size, stored size and content hash as 64-bit numbers,
// the length of its path as a 16-bit number, its codec and a reserved byte, then the path.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/file_system.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

/// The version of the pack format that writePack() writes and PackFile reads.
inline constexpr u32 kPackFormatVersion = 1;

/// Every entry's bytes start on a multiple of this offset, so a stored entry can be mapped into memory as it
/// is.
inline constexpr u64 kPackAlignment = 16;

/// How the bytes of a pack entry are stored.
enum class PackCodec : u8 {
    Stored = 0, ///< As they are.
    Lz4 = 1,    ///< One LZ4 block.
};

/// One file in a pack, as its table of contents lists it.
struct PackEntry {
    /// The path relative to the mount point, with '/' separators ("sprites/hero.png").
    std::string path = {};
    /// Where the stored bytes start in the pack file: a multiple of kPackAlignment.
    u64 offset = 0;
    /// The size of the file.
    u64 size = 0;
    /// The number of bytes in the pack: `size` for a stored entry, the size of the LZ4 block otherwise.
    u64 storedSize = 0;
    /// packContentHash() of the file.
    u64 hash = 0;
    /// How the bytes are stored.
    PackCodec codec = PackCodec::Stored;
};

/// A file for writePack().
struct PackInput {
    /// The path relative to the mount point. `\` counts as `/`; every component must be a name, as in a
    /// virtual path: not empty, not "." or "..", without ':'.
    std::string path = {};
    /// The content, borrowed for the call.
    std::span<const std::byte> bytes = {};
    /// false stores the file as it is, for files that are compressed already (PNG, OGG, fonts) and files that
    /// are read in ranges (streamed audio). true compresses it with LZ4 when that makes it at least an eighth
    /// smaller.
    bool compress = true;
};

/// The content hash of a pack entry: FNV-1a 64-bit of `bytes`, the function AssetId uses for paths.
[[nodiscard]] u64 packContentHash(std::span<const std::byte> bytes) noexcept;

/// A pack of `files`. The output depends only on the files: entries are ordered by the bytes of their paths
/// and compressed with fixed settings, so the same files always give the same bytes.
///
/// Errors: InvalidArgument (a path is not a valid relative path or longer than 65535 bytes, or two files have
/// the same path).
[[nodiscard]] Result<std::vector<std::byte>> writePack(std::span<const PackInput> files);

/// Whether a file of this name is compressed already (images, audio and fonts), so that compressing it again
/// would only cost time. Decided by the extension, without case.
[[nodiscard]] bool isCompressedFormat(std::string_view path) noexcept;

/// A file to pack with packFiles(): its path relative to the mount point and its content.
struct PackSource {
    /// The path, as PackInput::path.
    std::string path;
    /// The content.
    std::vector<std::byte> bytes;
};

/// The pack of `files`, as the pack tool and the editor's export make it (ADR-0035): a file is stored as it
/// is when its format is compressed already (isCompressedFormat()) or its sidecar marks it as streamed, so
/// that a stored entry can be read in ranges; the rest are compressed. The sidecar is `<file>.tmeta`, else
/// the old
/// `<file>.asset.json`, as the asset registry reads it. The bytes depend only on the files.
///
/// Errors: InvalidData (a sidecar is not valid), and those of writePack().
[[nodiscard]] Result<std::vector<std::byte>> packFiles(std::span<const PackSource> files);

/// A pack file opened for reading. It keeps its file open and reads one entry at a time; the table of
/// contents is read once, when the pack is opened. Move-only. Not thread-safe: asset loading is
/// single-threaded in v1.
class PackFile {
public:
    /// Opens the pack at `path` of `fileSystem` and reads its table of contents. The file system is not used
    /// after the call.
    ///
    /// Errors: those of FileSystem::openRead(), and InvalidData when the file is not a pack (a wrong magic),
    /// has another format version, or has a table of contents that is truncated, unsorted, lists a path
    /// twice, lists an invalid path or an unknown codec, or points outside the file. The message names
    /// `path`.
    [[nodiscard]] static Result<PackFile> open(platform::FileSystem& fileSystem, std::string_view path);

    /// Reads the table of contents of the pack that `file` holds; `name` names it in error messages. Errors:
    /// the InvalidData errors of open().
    [[nodiscard]] static Result<PackFile> open(std::unique_ptr<platform::FileReader> file, std::string name);

    /// Every entry, sorted by the bytes of its path.
    [[nodiscard]] std::span<const PackEntry> entries() const noexcept { return m_entries; }

    /// The entry of `path` (relative to the mount point, with '/' separators), or nullptr. A binary search.
    [[nodiscard]] const PackEntry* find(std::string_view path) const noexcept;

    /// The content of `entry`, which must be one of entries(). Debug builds check the content hash.
    ///
    /// Errors: IoFailure (reading the file failed), InvalidData (the LZ4 block does not decompress to the
    /// entry's size, or, in debug builds, the content does not have the entry's hash). The message names the
    /// pack and the entry.
    [[nodiscard]] Result<std::vector<std::byte>> read(const PackEntry& entry);

    /// The content of the entry of `path`: find(), then read(). Errors: NotFound (the pack has no such
    /// entry), and those of read().
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view path);

    /// Reads every entry and checks its content hash in every build, for a pack tool's `verify` command.
    /// Errors: those of read(), and InvalidData for the first entry whose content does not have its hash.
    [[nodiscard]] Result<void> verify();

    /// The name the pack was opened with: its path, or the name given to open().
    [[nodiscard]] std::string_view name() const noexcept { return m_name; }

private:
    PackFile(std::unique_ptr<platform::FileReader> file, std::string name,
             std::vector<PackEntry> entries) noexcept;

    [[nodiscard]] Result<std::vector<std::byte>> readUnchecked(const PackEntry& entry);

    std::unique_ptr<platform::FileReader> m_file;
    std::string m_name;
    std::vector<PackEntry> m_entries;
};

} // namespace teserra::assets
