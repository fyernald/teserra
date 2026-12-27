#include <teserra/assets/pack_file.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/config.hpp>

#include "relative_path.hpp"
#include <lz4.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <limits>
#include <string>
#include <utility>

namespace teserra::assets {

namespace {

constexpr std::array<std::byte, 4> kMagic{std::byte{'T'}, std::byte{'P'}, std::byte{'A'}, std::byte{'K'}};
constexpr u64 kHeaderSize = 32;
// offset, size, stored size, hash (8 bytes each), path length (2), codec (1), reserved (1).
constexpr u64 kEntryFixedSize = 36;
constexpr usize kMaxPathLength = 0xFFFF;
// LZ4 blocks hold at most LZ4_MAX_INPUT_SIZE bytes; larger files are stored.
constexpr u64 kMaxLz4Size = static_cast<u64>(LZ4_MAX_INPUT_SIZE);
constexpr u64 kMaxInt = static_cast<u64>(std::numeric_limits<int>::max());
// An LZ4 block decompresses to at most 255 times its size, so a larger size is a damaged entry and is
// rejected before its buffer is allocated.
constexpr u64 kMaxLz4Ratio = 255;

// Appends little-endian numbers and bytes to a pack being written.
class ByteWriter {
public:
    explicit ByteWriter(std::vector<std::byte>& bytes) noexcept
        : m_bytes(&bytes) {}

    template <typename T>
    void number(T value) {
        for (usize index = 0; index < sizeof(T); ++index) {
            m_bytes->push_back(static_cast<std::byte>((static_cast<u64>(value) >> (8U * index)) & 0xFFU));
        }
    }

    void bytes(std::span<const std::byte> data) { m_bytes->insert(m_bytes->end(), data.begin(), data.end()); }

    void padTo(u64 alignment) {
        while (m_bytes->size() % alignment != 0) {
            m_bytes->push_back(std::byte{0});
        }
    }

private:
    std::vector<std::byte>* m_bytes;
};

// Reads little-endian numbers from a table of contents; reading past the end sets failed().
class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes) noexcept
        : m_bytes(bytes) {}

    template <typename T>
    [[nodiscard]] T number() noexcept {
        if (m_bytes.size() - m_position < sizeof(T)) {
            m_failed = true;
            m_position = m_bytes.size();
            return T{};
        }
        u64 value = 0;
        for (usize index = 0; index < sizeof(T); ++index) {
            value |= static_cast<u64>(m_bytes[m_position + index]) << (8U * index);
        }
        m_position += sizeof(T);
        return static_cast<T>(value);
    }

    [[nodiscard]] std::string text(usize length) {
        if (m_bytes.size() - m_position < length) {
            m_failed = true;
            m_position = m_bytes.size();
            return {};
        }
        std::string result(length, '\0');
        std::ranges::transform(m_bytes.subspan(m_position, length), result.begin(),
                               [](std::byte byte) { return static_cast<char>(byte); });
        m_position += length;
        return result;
    }

    [[nodiscard]] bool failed() const noexcept { return m_failed; }
    [[nodiscard]] bool atEnd() const noexcept { return m_position == m_bytes.size(); }

private:
    std::span<const std::byte> m_bytes;
    usize m_position = 0;
    bool m_failed = false;
};

[[nodiscard]] std::string_view problemText(detail::RelativePathProblem problem) noexcept {
    switch (problem) {
        case detail::RelativePathProblem::None:
            return "is valid";
        case detail::RelativePathProblem::Empty:
            return "is empty";
        case detail::RelativePathProblem::Colon:
            return "contains ':'";
        case detail::RelativePathProblem::EmptyComponent:
            return "has an empty component (a leading, trailing or doubled '/')";
        case detail::RelativePathProblem::DotComponent:
            return "has a '.' or '..' component";
    }
    return "is invalid";
}

// The stored bytes of `input`: an LZ4 block when that makes the file at least an eighth smaller, else the
// file.
struct StoredBytes {
    std::vector<std::byte> compressed;
    PackCodec codec = PackCodec::Stored;
};

[[nodiscard]] StoredBytes compress(const PackInput& input) {
    const u64 size = input.bytes.size();
    if (!input.compress || size == 0 || size > kMaxLz4Size) {
        return {};
    }
    const int sourceSize = static_cast<int>(size);
    std::vector<std::byte> compressed(static_cast<usize>(LZ4_compressBound(sourceSize)));
    const int written = LZ4_compress_default(reinterpret_cast<const char*>(input.bytes.data()),
                                             reinterpret_cast<char*>(compressed.data()), sourceSize,
                                             static_cast<int>(compressed.size()));
    if (written <= 0 || static_cast<u64>(written) * 8 > size * 7) {
        return {};
    }
    compressed.resize(static_cast<usize>(written));
    return {.compressed = std::move(compressed), .codec = PackCodec::Lz4};
}

[[nodiscard]] Unexpected invalidPack(std::string_view name, std::string_view problem) {
    return fail(ErrorCode::InvalidData, Module::Assets, "'{}' is not a valid pack file: {}", name, problem);
}

// The `count` entries of the table of contents `table`, checked against the layout of a pack whose table
// starts at `tableOffset`: valid sorted paths, known codecs, and stored bytes between the header and the
// table.
[[nodiscard]] Result<std::vector<PackEntry>>
readTable(std::string_view name, std::span<const std::byte> table, u32 count, u64 tableOffset) {
    if (table.size() / kEntryFixedSize < count) {
        return invalidPack(name, std::format("its table of contents is too short for {} entries", count));
    }
    std::vector<PackEntry> entries;
    entries.reserve(count);
    ByteReader reader{table};
    for (u32 index = 0; index < count; ++index) {
        PackEntry entry;
        entry.offset = reader.number<u64>();
        entry.size = reader.number<u64>();
        entry.storedSize = reader.number<u64>();
        entry.hash = reader.number<u64>();
        const auto pathLength = reader.number<u16>();
        const auto codec = reader.number<u8>();
        static_cast<void>(reader.number<u8>()); // reserved
        entry.path = reader.text(pathLength);
        if (reader.failed()) {
            return invalidPack(name, "its table of contents is truncated");
        }
        if (const detail::RelativePathCheck check = detail::checkRelativePath(entry.path);
            check.problem != detail::RelativePathProblem::None ||
            entry.path.find('\\') != std::string::npos) {
            return invalidPack(name, std::format("the path of entry '{}' {}", entry.path,
                                                 check.problem != detail::RelativePathProblem::None
                                                     ? problemText(check.problem)
                                                     : "contains '\\'"));
        }
        if (!entries.empty() && entries.back().path >= entry.path) {
            return invalidPack(name, std::format("entry '{}' is listed twice or out of order", entry.path));
        }
        if (codec > static_cast<u8>(PackCodec::Lz4)) {
            return invalidPack(name, std::format("entry '{}' has the unknown codec {}", entry.path, codec));
        }
        entry.codec = static_cast<PackCodec>(codec);
        const bool storedSizeFits = entry.codec == PackCodec::Stored
                                        ? entry.storedSize == entry.size
                                        : entry.size <= kMaxLz4Size && entry.storedSize <= kMaxInt;
        const bool insideData = entry.offset >= kHeaderSize && entry.offset % kPackAlignment == 0 &&
                                entry.offset <= tableOffset && entry.storedSize <= tableOffset - entry.offset;
        if (!storedSizeFits || !insideData) {
            return invalidPack(name, std::format("entry '{}' points outside the pack's data", entry.path));
        }
        if (entry.codec == PackCodec::Lz4 && entry.size > entry.storedSize * kMaxLz4Ratio) {
            return invalidPack(name,
                               std::format("entry '{}' claims {} bytes, more than its {} LZ4 bytes can hold",
                                           entry.path, entry.size, entry.storedSize));
        }
        entries.push_back(std::move(entry));
    }
    if (!reader.atEnd()) {
        return invalidPack(name, "its table of contents is longer than its entries");
    }
    return entries;
}

} // namespace

u64 packContentHash(std::span<const std::byte> bytes) noexcept {
    u64 hash = 0xcbf2'9ce4'8422'2325ULL;
    for (const std::byte byte : bytes) {
        hash ^= static_cast<u8>(byte);
        hash *= 0x0000'0100'0000'01b3ULL;
    }
    return hash;
}

Result<std::vector<std::byte>> writePack(std::span<const PackInput> files) {
    std::vector<std::pair<std::string, const PackInput*>> sorted;
    sorted.reserve(files.size());
    for (const PackInput& input : files) {
        std::string path = input.path;
        std::ranges::replace(path, '\\', '/');
        if (const detail::RelativePathCheck check = detail::checkRelativePath(path);
            check.problem != detail::RelativePathProblem::None) {
            return fail(ErrorCode::InvalidArgument, Module::Assets, "Cannot pack '{}': the path {}",
                        input.path, problemText(check.problem));
        }
        if (path.size() > kMaxPathLength) {
            return fail(ErrorCode::InvalidArgument, Module::Assets,
                        "Cannot pack '{}...': the path is longer than {} bytes", path.substr(0, 64),
                        kMaxPathLength);
        }
        sorted.emplace_back(std::move(path), &input);
    }
    std::ranges::sort(sorted, {}, &std::pair<std::string, const PackInput*>::first);
    const auto duplicate =
        std::ranges::adjacent_find(sorted, {}, &std::pair<std::string, const PackInput*>::first);
    if (duplicate != sorted.end()) {
        return fail(ErrorCode::InvalidArgument, Module::Assets, "Cannot pack '{}' twice", duplicate->first);
    }
    if (sorted.size() > std::numeric_limits<u32>::max()) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Cannot pack {} files: a pack holds at most {}", sorted.size(),
                    std::numeric_limits<u32>::max());
    }

    std::vector<std::byte> pack(kHeaderSize);
    ByteWriter writer{pack};
    std::vector<PackEntry> entries;
    entries.reserve(sorted.size());
    for (auto& [path, input] : sorted) {
        const StoredBytes stored = compress(*input);
        writer.padTo(kPackAlignment);
        const std::span<const std::byte> data =
            stored.codec == PackCodec::Stored ? input->bytes : std::span<const std::byte>(stored.compressed);
        entries.push_back({.path = std::move(path),
                           .offset = pack.size(),
                           .size = input->bytes.size(),
                           .storedSize = data.size(),
                           .hash = packContentHash(input->bytes),
                           .codec = stored.codec});
        writer.bytes(data);
    }
    writer.padTo(kPackAlignment);
    const u64 tableOffset = pack.size();
    for (const PackEntry& entry : entries) {
        writer.number(entry.offset);
        writer.number(entry.size);
        writer.number(entry.storedSize);
        writer.number(entry.hash);
        writer.number(static_cast<u16>(entry.path.size()));
        writer.number(static_cast<u8>(entry.codec));
        writer.number(u8{0});
        writer.bytes(std::as_bytes(std::span(entry.path)));
    }
    const u64 tableSize = pack.size() - tableOffset;

    std::vector<std::byte> header;
    header.reserve(kHeaderSize);
    ByteWriter headerWriter{header};
    headerWriter.bytes(kMagic);
    headerWriter.number(kPackFormatVersion);
    headerWriter.number(static_cast<u32>(entries.size()));
    headerWriter.number(u32{0});
    headerWriter.number(tableOffset);
    headerWriter.number(tableSize);
    std::ranges::copy(header, pack.begin());
    return pack;
}

PackFile::PackFile(std::unique_ptr<platform::FileReader> file, std::string name,
                   std::vector<PackEntry> entries) noexcept
    : m_file(std::move(file)), m_name(std::move(name)), m_entries(std::move(entries)) {
}

Result<PackFile> PackFile::open(platform::FileSystem& fileSystem, std::string_view path) {
    TESERRA_TRY_ASSIGN(std::unique_ptr<platform::FileReader> file, fileSystem.openRead(path));
    return open(std::move(file), std::string(path));
}

Result<PackFile> PackFile::open(std::unique_ptr<platform::FileReader> file, std::string name) {
    TESERRA_ASSERT(file != nullptr, "PackFile '{}' opened without a file", name);
    const u64 fileSize = file->size();
    if (fileSize < kHeaderSize) {
        return invalidPack(name, std::format("it has {} bytes, fewer than a pack header", fileSize));
    }
    std::array<std::byte, kHeaderSize> header{};
    TESERRA_TRY(file->read(0, header));
    if (!std::ranges::equal(std::span(header).first(kMagic.size()), kMagic)) {
        return invalidPack(name, "it does not start with 'TPAK'");
    }
    ByteReader reader{std::span(header).subspan(kMagic.size())};
    const auto version = reader.number<u32>();
    const auto count = reader.number<u32>();
    static_cast<void>(reader.number<u32>()); // reserved
    const auto tableOffset = reader.number<u64>();
    const auto tableSize = reader.number<u64>();
    if (version != kPackFormatVersion) {
        return invalidPack(name, std::format("it has format version {}, this engine reads version {}",
                                             version, kPackFormatVersion));
    }
    if (tableOffset < kHeaderSize || tableOffset > fileSize || tableSize != fileSize - tableOffset) {
        return invalidPack(name, "its table of contents does not end the file");
    }

    std::vector<std::byte> table(static_cast<usize>(tableSize));
    TESERRA_TRY(file->read(tableOffset, table));
    TESERRA_TRY_ASSIGN(std::vector<PackEntry> entries, readTable(name, table, count, tableOffset));
    return PackFile(std::move(file), std::move(name), std::move(entries));
}

const PackEntry* PackFile::find(std::string_view path) const noexcept {
    const auto found = std::ranges::lower_bound(m_entries, path, {}, &PackEntry::path);
    return found != m_entries.end() && found->path == path ? &*found : nullptr;
}

Result<std::vector<std::byte>> PackFile::read(const PackEntry& entry) {
    TESERRA_TRY_ASSIGN(std::vector<std::byte> bytes, readUnchecked(entry));
    if constexpr (TESERRA_DEBUG_BUILD != 0) {
        if (packContentHash(bytes) != entry.hash) {
            return fail(ErrorCode::InvalidData, Module::Assets,
                        "Entry '{}' of pack '{}' does not have its content hash; the pack is damaged",
                        entry.path, m_name);
        }
    }
    return bytes;
}

Result<std::vector<std::byte>> PackFile::readFile(std::string_view path) {
    const PackEntry* entry = find(path);
    if (entry == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "Pack '{}' has no entry '{}'", m_name, path);
    }
    return read(*entry);
}

Result<void> PackFile::verify() {
    for (const PackEntry& entry : m_entries) {
        TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, readUnchecked(entry));
        if (packContentHash(bytes) != entry.hash) {
            return fail(ErrorCode::InvalidData, Module::Assets,
                        "Entry '{}' of pack '{}' does not have its content hash; the pack is damaged",
                        entry.path, m_name);
        }
    }
    return {};
}

Result<std::vector<std::byte>> PackFile::readUnchecked(const PackEntry& entry) {
    TESERRA_ASSERT(&entry >= m_entries.data() && &entry < m_entries.data() + m_entries.size(),
                   "Entry '{}' is not an entry of pack '{}'", entry.path, m_name);
    std::vector<std::byte> stored(static_cast<usize>(entry.storedSize));
    if (Result<void> read = m_file->read(entry.offset, stored); !read) {
        Error error = std::move(read.error());
        error.message =
            std::format("Cannot read entry '{}' of pack '{}': {}", entry.path, m_name, error.message);
        return Unexpected(std::move(error));
    }
    if (entry.codec == PackCodec::Stored) {
        return stored;
    }
    std::vector<std::byte> bytes(static_cast<usize>(entry.size));
    const int decompressed = LZ4_decompress_safe(
        reinterpret_cast<const char*>(stored.data()), reinterpret_cast<char*>(bytes.data()),
        static_cast<int>(stored.size()), static_cast<int>(bytes.size()));
    if (decompressed < 0 || static_cast<u64>(decompressed) != entry.size) {
        return fail(ErrorCode::InvalidData, Module::Assets,
                    "Entry '{}' of pack '{}' does not decompress to its {} bytes; the pack is damaged",
                    entry.path, m_name, entry.size);
    }
    return bytes;
}

namespace {

constexpr std::array<std::string_view, 11> kCompressedExtensions{
    ".png", ".jpg", ".jpeg", ".ogg", ".mp3", ".flac", ".ttf", ".otf", ".woff", ".woff2", ".zip"};

// The names of a file's sidecar, in the order AssetRegistry reads them: "<file>.tmeta", then the name it had
// before ADR-0039.
constexpr std::array<std::string_view, 2> kSidecarSuffixes{".tmeta", ".asset.json"};

bool endsWithIgnoringCase(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size() &&
           std::ranges::equal(text.substr(text.size() - suffix.size()), suffix, [](char left, char right) {
               return std::tolower(static_cast<unsigned char>(left)) == right;
           });
}

// Whether the sidecar of `name` among `files` marks the file as streamed.
Result<bool> isStreamed(std::span<const PackSource> files, const std::string& name) {
    for (const std::string_view suffix : kSidecarSuffixes) {
        const std::string sidecar = name + std::string(suffix);
        const auto found = std::ranges::find(files, sidecar, &PackSource::path);
        if (found == files.end()) {
            continue;
        }
        TESERRA_TRY_ASSIGN(const AssetImportSettings settings, parseImportSettings(found->bytes, sidecar));
        return settings.stream;
    }
    return false;
}

} // namespace

bool isCompressedFormat(std::string_view path) noexcept {
    return std::ranges::any_of(kCompressedExtensions, [&](std::string_view extension) {
        return endsWithIgnoringCase(path, extension);
    });
}

Result<std::vector<std::byte>> packFiles(std::span<const PackSource> files) {
    std::vector<PackInput> inputs;
    inputs.reserve(files.size());
    for (const PackSource& file : files) {
        TESERRA_TRY_ASSIGN(const bool streamed, isStreamed(files, file.path));
        inputs.push_back({.path = file.path,
                          .bytes = file.bytes,
                          .compress = !streamed && !isCompressedFormat(file.path)});
    }
    return writePack(inputs);
}

} // namespace teserra::assets
