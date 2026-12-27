#include <teserra/editor/layout_file.hpp>

#include <teserra/editor/editor_window.hpp>
#include <teserra/platform/file_system.hpp>

#include <span>
#include <utility>
#include <vector>

namespace teserra::editor {

LayoutFile::LayoutFile(EditorWindow& window, platform::FileSystem& files, std::string path)
    : m_window(window), m_files(files), m_path(std::move(path)) {
}

bool LayoutFile::load() {
    if (m_path.empty()) {
        return false;
    }
    const Result<std::vector<std::byte>> bytes = m_files.readFile(m_path);
    if (!bytes) {
        return false; // the first start, or a file that went: the default layout
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size()); // NOLINT
    return m_window.loadLayout(text);
}

Result<bool> LayoutFile::saveIfChanged() {
    if (!m_window.takeLayoutChanged()) {
        return false;
    }
    TESERRA_TRY(save());
    return true;
}

Result<void> LayoutFile::save() {
    if (m_path.empty()) {
        return {};
    }
    const std::string text = m_window.saveLayout();
    return m_files.writeFile(m_path, std::as_bytes(std::span(text.data(), text.size())));
}

} // namespace teserra::editor
