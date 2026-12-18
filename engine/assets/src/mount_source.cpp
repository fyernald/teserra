#include "mount_source.hpp"

#include <utility>

namespace teserra::assets::detail {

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

Result<std::vector<std::byte>> PackSource::read(std::string_view relative) {
    TESERRA_TRY(refresh());
    return m_pack.readFile(relative);
}

Result<platform::FileStamp> PackSource::stamp(std::string_view relative) {
    TESERRA_TRY(refresh());
    const PackEntry* entry = m_pack.find(relative);
    if (entry == nullptr) {
        return fail(ErrorCode::NotFound, Module::Assets, "The pack '{}' has no entry '{}'", m_pack.name(),
                    relative);
    }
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

} // namespace teserra::assets::detail
