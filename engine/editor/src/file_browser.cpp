#include "file_browser.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <utility>

namespace teserra::editor::detail {

namespace {

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path fromUtf8(const std::string& text) {
    return {std::u8string(text.begin(), text.end())};
}

} // namespace

FileBrowser::FileBrowser(std::string directory)
    : m_directory(std::move(directory)) {
}

void FileBrowser::start(bool save, const std::string& suggested) {
    m_save = save;
    m_name.clear();
    if (!suggested.empty()) {
        const std::filesystem::path path = fromUtf8(suggested);
        if (path.has_parent_path()) {
            m_directory = utf8(path.parent_path());
        }
        m_name = utf8(path.filename());
    }
    list();
}

void FileBrowser::list() {
    m_folders.clear();
    m_scenes.clear();
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(fromUtf8(m_directory), error)) {
        std::error_code entryError;
        const std::string name = utf8(entry.path().filename());
        if (name.starts_with('.')) {
            continue;
        }
        if (entry.is_directory(entryError)) {
            m_folders.push_back(name);
        } else if (entry.path().extension() == kExtension) {
            m_scenes.push_back(name);
        }
    }
    std::ranges::sort(m_folders);
    std::ranges::sort(m_scenes);
}

std::string FileBrowser::picked() const {
    std::string name = m_name;
    if (m_save && !name.empty() && !name.ends_with(kExtension)) {
        name += kExtension;
    }
    return utf8(fromUtf8(m_directory) / fromUtf8(name));
}

void FileBrowser::enter(const std::string& folder) {
    m_directory = utf8(fromUtf8(m_directory) / fromUtf8(folder));
    list();
}

void FileBrowser::up() {
    const std::filesystem::path parent = fromUtf8(m_directory).parent_path();
    if (!parent.empty() && parent != fromUtf8(m_directory)) {
        m_directory = utf8(parent);
        list();
    }
}

bool FileBrowser::usable() const {
    return m_save ? !m_name.empty() : std::ranges::find(m_scenes, m_name) != m_scenes.end();
}

} // namespace teserra::editor::detail
