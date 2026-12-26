#include <teserra/editor/scene_files.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/platform/file_system.hpp>

#include <span>
#include <utility>
#include <vector>

namespace teserra::editor {

namespace {

constexpr std::string_view kAutosaveSuffix = ".autosave";

Result<std::string> readText(platform::FileSystem& files, std::string_view path) {
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, files.readFile(path));
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()); // NOLINT
}

} // namespace

std::string autosavePath(std::string_view scenePath, const AutosaveOptions& options) {
    if (scenePath.empty()) {
        return options.untitledPath;
    }
    std::string path(scenePath);
    path += kAutosaveSuffix;
    return path;
}

SceneFiles::SceneFiles(Document& document, platform::FileSystem& files, AutosaveOptions options)
    : m_document(document), m_files(files), m_options(std::move(options)) {
}

Result<void> SceneFiles::open(std::string path) {
    const Result<std::string> text = readText(m_files, path);
    if (!text) {
        m_document.clear();
        m_document.setPath(std::move(path));
        return Unexpected(text.error());
    }
    m_autosaved = 0;
    m_sinceAutosave = 0.0;
    return m_document.open(*text, std::move(path));
}

void SceneFiles::newScene() {
    m_document.clear();
    m_autosaved = 0;
    m_sinceAutosave = 0.0;
}

Result<void> SceneFiles::save() {
    if (m_document.path().empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Editor, "The scene has no file yet: save it as one");
    }
    TESERRA_TRY_ASSIGN(const std::string text, m_document.save());
    TESERRA_TRY(write(m_document.path(), text));
    m_document.markSaved();
    discardRecovery(m_document.path());
    m_autosaved = 0;
    return {};
}

Result<void> SceneFiles::saveAs(std::string path) {
    if (path.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Editor, "A scene needs a file name to be saved");
    }
    TESERRA_TRY_ASSIGN(const std::string text, m_document.save());
    TESERRA_TRY(write(path, text));
    // The work the old file's autosave held is in the new file now.
    const std::string old(m_document.path());
    m_document.setPath(std::move(path));
    m_document.markSaved();
    discardRecovery(old);
    discardRecovery(m_document.path());
    m_autosaved = 0;
    return {};
}

bool SceneFiles::hasRecovery(std::string_view scenePath) {
    const std::string autosave = autosavePath(scenePath, m_options);
    if (autosave.empty() || !m_files.exists(autosave)) {
        return false;
    }
    if (scenePath.empty() || !m_files.exists(scenePath)) {
        return true;
    }
    const Result<platform::FileStamp> saved = m_files.stamp(scenePath);
    const Result<platform::FileStamp> autosaved = m_files.stamp(autosave);
    return saved && autosaved && autosaved->modified > saved->modified;
}

Result<void> SceneFiles::recover(std::string scenePath) {
    const std::string autosave = autosavePath(scenePath, m_options);
    const Result<std::string> text = readText(m_files, autosave);
    if (!text) {
        m_document.clear();
        m_document.setPath(std::move(scenePath));
        return Unexpected(text.error());
    }
    TESERRA_TRY(m_document.open(*text, std::move(scenePath)));
    m_document.markUnsaved();
    // The autosave holds this state already.
    m_autosaved = m_document.revision();
    m_sinceAutosave = 0.0;
    return {};
}

void SceneFiles::discardRecovery(std::string_view scenePath) {
    const std::string autosave = autosavePath(scenePath, m_options);
    if (!autosave.empty() && m_files.exists(autosave)) {
        static_cast<void>(m_files.removeFile(autosave));
    }
}

Result<bool> SceneFiles::autosave(f64 deltaSeconds) {
    m_sinceAutosave += deltaSeconds;
    if (m_sinceAutosave < m_options.intervalSeconds) {
        return false;
    }
    return autosaveNow();
}

Result<bool> SceneFiles::autosaveNow() {
    const std::string path = autosavePath(m_document.path(), m_options);
    if (path.empty() || !m_document.modified() || m_document.revision() == m_autosaved) {
        return false;
    }
    // Waits for another interval whether or not the write works, so a failing disk is not tried every frame.
    m_sinceAutosave = 0.0;
    TESERRA_TRY_ASSIGN(const std::string text, m_document.save());
    TESERRA_TRY(write(path, text));
    m_autosaved = m_document.revision();
    return true;
}

Result<void> SceneFiles::write(std::string_view path, std::string_view text) {
    return m_files.writeFile(path, std::as_bytes(std::span(text.data(), text.size())));
}

} // namespace teserra::editor
