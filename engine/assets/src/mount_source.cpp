#include "mount_source.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <span>
#include <utility>

namespace teserra::assets::detail {

namespace {

// Checks that `count` bytes at `offset` are inside a file of `size` bytes named `name`.
[[nodiscard]] Result<void> checkRange(u64 size, u64 offset, usize count, std::string_view name) {
    if (offset > size || count > size - offset) {
        return fail(ErrorCode::InvalidArgument, Module::Assets,
                    "Cannot read {} bytes at offset {} of '{}': it has {} bytes", count, offset, name, size);
    }
    return {};
}

// A stored pack entry, read from its own reader of the pack file so that it can be read while the pack is.
class StoredEntryReader final : public platform::FileReader {
public:
    StoredEntryReader(std::unique_ptr<platform::FileReader> pack, const PackEntry& entry, std::string name)
        : m_pack(std::move(pack)), m_offset(entry.offset), m_size(entry.size), m_name(std::move(name)) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] Result<void> read(u64 offset, std::span<std::byte> bytes) override {
        TESERRA_TRY(checkRange(m_size, offset, bytes.size(), m_name));
        if (Result<void> read = m_pack->read(m_offset + offset, bytes); !read) {
            Error error = std::move(read.error());
            error.message = std::format("Cannot read '{}': {}", m_name, error.message);
            return Unexpected(std::move(error));
        }
        return {};
    }

private:
    std::unique_ptr<platform::FileReader> m_pack;
    u64 m_offset;
    u64 m_size;
    std::string m_name;
};

// A compressed pack entry, decompressed when it is opened: an LZ4 block cannot be read in ranges.
class BytesReader final : public platform::FileReader {
public:
    BytesReader(std::vector<std::byte> bytes, std::string name)
        : m_bytes(std::move(bytes)), m_name(std::move(name)) {}

    [[nodiscard]] u64 size() const noexcept override { return m_bytes.size(); }

    [[nodiscard]] Result<void> read(u64 offset, std::span<std::byte> bytes) override {
        TESERRA_TRY(checkRange(m_bytes.size(), offset, bytes.size(), m_name));
        std::ranges::copy(
            std::span<const std::byte>(m_bytes).subspan(static_cast<usize>(offset), bytes.size()),
            bytes.begin());
        return {};
    }

private:
    std::vector<std::byte> m_bytes;
    std::string m_name;
};

} // namespace

std::optional<std::string> DirectorySource::pathOf(std::string_view relative) const {
    return fullPath(relative);
}

std::string DirectorySource::fullPath(std::string_view relative) const {
    std::string path;
    path.reserve(m_directory.size() + 1 + relative.size());
    path.append(m_directory);
    path.push_back('/');
    path.append(relative);
    return path;
}

Result<std::vector<std::byte>> DirectorySource::read(std::string_view relative) {
    return m_fileSystem->readFile(fullPath(relative));
}

Result<platform::FileStamp> DirectorySource::stamp(std::string_view relative) {
    return m_fileSystem->stamp(fullPath(relative));
}

Result<std::unique_ptr<platform::FileReader>> DirectorySource::openRead(std::string_view relative) {
    return m_fileSystem->openRead(fullPath(relative));
}

Result<std::vector<std::byte>> PackSource::read(std::string_view relative) {
    const std::lock_guard lock(m_mutex);
    TESERRA_TRY(refresh());
    return m_pack.readFile(relative);
}

Result<platform::FileStamp> PackSource::stamp(std::string_view relative) {
    const std::lock_guard lock(m_mutex);
    TESERRA_TRY(refresh());
    TESERRA_TRY_ASSIGN(const PackEntry* entry, entryOf(relative));
    // An entry has no time of its own: it changes when the pack does.
    return platform::FileStamp{.modified = m_opened.modified, .size = entry->size};
}

Result<void> PackSource::refresh() {
    TESERRA_TRY_ASSIGN(const platform::FileStamp current, m_fileSystem->stamp(m_packPath));
    if (current == m_opened) {
        return {};
    }
    // The stamp is taken before the file is opened: a write in between makes the next call open it again.
    TESERRA_TRY_ASSIGN(PackFile reopened, PackFile::open(*m_fileSystem, m_packPath));
    m_pack = std::move(reopened);
    m_opened = current;
    return {};
}

Result<std::unique_ptr<platform::FileReader>> PackSource::openRead(std::string_view relative) {
    const std::lock_guard lock(m_mutex);
    TESERRA_TRY(refresh());
    TESERRA_TRY_ASSIGN(const PackEntry* entry, entryOf(relative));
    std::string name = std::format("{}/{}", m_pack.name(), entry->path);
    if (entry->codec != PackCodec::Stored) {
        TESERRA_TRY_ASSIGN(std::vector<std::byte> bytes, m_pack.read(*entry));
        return std::make_unique<BytesReader>(std::move(bytes), std::move(name));
    }
    TESERRA_TRY_ASSIGN(std::unique_ptr<platform::FileReader> pack, m_fileSystem->openRead(m_packPath));
    if (entry->offset > pack->size() || entry->size > pack->size() - entry->offset) {
        return fail(ErrorCode::InvalidData, Module::Assets,
                    "Entry '{}' of pack '{}' ends after the pack, which changed after it was opened",
                    entry->path, m_pack.name());
    }
    return std::make_unique<StoredEntryReader>(std::move(pack), *entry, std::move(name));
}

Result<const PackEntry*> PackSource::entryOf(std::string_view relative) const {
    const PackEntry* entry = m_pack.find(relative);
    if (entry == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "The pack '{}' has no entry '{}'", m_pack.name(),
                    relative);
    }
    return entry;
}

} // namespace teserra::assets::detail
