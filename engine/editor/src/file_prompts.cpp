#include <teserra/editor/file_prompts.hpp>

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/engine/app.hpp>

#include "file_browser.hpp"
#include <imgui.h>

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace teserra::editor {

namespace {

constexpr const char* kUnsavedTitle = "Unsaved changes";
constexpr const char* kRecoverTitle = "Recover unsaved work";
constexpr const char* kOpenTitle = "Open scene";
constexpr const char* kSaveTitle = "Save scene as";
constexpr const char* kErrorTitle = "Something went wrong";

// The name a question uses for the document: its file's name, or "the new scene".
std::string sceneName(const Document& document) {
    const std::string_view path = document.path();
    if (path.empty()) {
        return "the new scene";
    }
    const usize slash = path.find_last_of("/\\");
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// Opens the modal `title` this frame if it is not open, and begins it; false while it is not shown.
bool beginModal(const char* title) {
    if (!ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
    return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
}

} // namespace

FilePrompts::FilePrompts(SceneFiles& files, std::string directory)
    : m_files(files), m_browser(std::make_unique<detail::FileBrowser>(std::move(directory))) {
}

FilePrompts::~FilePrompts() = default;

void FilePrompts::newScene() {
    askUnsaved(Then::New);
}

void FilePrompts::openScene() {
    askUnsaved(Then::OpenDialog);
}

void FilePrompts::openScene(std::string path) {
    m_thenPath = std::move(path);
    askUnsaved(Then::OpenPath);
}

void FilePrompts::save() {
    m_error.clear();
    if (m_files.document().path().empty()) {
        saveAs();
        return;
    }
    if (const Result<void> saved = m_files.save(); !saved) {
        report("save", std::format("{}", saved.error()));
    }
}

void FilePrompts::saveAs() {
    m_error.clear();
    m_saveThen = false;
    m_browser->start(true, std::string(m_files.document().path()));
    m_asking = Asking::SaveDialog;
}

void FilePrompts::quit() {
    if (m_app != nullptr) {
        askUnsaved(Then::Quit);
    }
}

bool FilePrompts::requestQuit(engine::App& app) {
    m_app = &app;
    if (!m_files.document().modified()) {
        return true;
    }
    askUnsaved(Then::Quit);
    return false;
}

void FilePrompts::offerUntitledRecovery() {
    if (m_files.hasRecovery({})) {
        m_thenPath.clear();
        m_asking = Asking::Recover;
    }
}

void FilePrompts::askUnsaved(Then then) {
    if (isAsking()) {
        return; // one question at a time
    }
    m_error.clear();
    m_then = then;
    if (m_files.document().modified()) {
        m_asking = Asking::Unsaved;
        return;
    }
    proceed();
}

void FilePrompts::answer(Answer answer) {
    if (m_asking != Asking::Unsaved) {
        return;
    }
    m_asking = Asking::Nothing;
    switch (answer) {
        case Answer::Cancel:
            m_then = Then::Nothing;
            return;
        case Answer::DontSave:
            // The work is not wanted, so neither is its autosave.
            m_files.discardRecovery(m_files.document().path());
            proceed();
            return;
        case Answer::Save:
            if (m_files.document().path().empty()) {
                m_browser->start(true, {});
                m_saveThen = true;
                m_asking = Asking::SaveDialog;
                return;
            }
            if (const Result<void> saved = m_files.save(); !saved) {
                m_then = Then::Nothing;
                report("save", std::format("{}", saved.error()));
                return;
            }
            proceed();
            return;
    }
}

void FilePrompts::proceed() {
    const Then then = std::exchange(m_then, Then::Nothing);
    switch (then) {
        case Then::Nothing:
            return;
        case Then::New:
            m_files.newScene();
            return;
        case Then::OpenDialog:
            m_browser->start(false, {});
            m_asking = Asking::OpenDialog;
            return;
        case Then::OpenPath:
            if (m_files.hasRecovery(m_thenPath)) {
                m_asking = Asking::Recover;
                return;
            }
            finishOpen(m_thenPath, false);
            return;
        case Then::Quit:
            if (m_app != nullptr) {
                m_app->quit();
            }
            return;
    }
}

void FilePrompts::finishOpen(const std::string& path, bool recover) {
    const Result<void> opened = recover ? m_files.recover(path) : m_files.open(path);
    if (!opened) {
        report("open", std::format("{}", opened.error()));
    }
}

void FilePrompts::report(std::string_view action, std::string_view message) {
    TESERRA_LOG_ERROR(LogCategory::App, "The editor could not {} the scene: {}", action, message);
    m_error = std::format("Could not {} the scene: {}", action, message);
    m_asking = Asking::Error;
}

void FilePrompts::draw(EditorContext& context) {
    if (context.app != nullptr) {
        m_app = context.app;
    }
    if (const Result<bool> saved = m_files.autosave(static_cast<f64>(ImGui::GetIO().DeltaTime)); !saved) {
        TESERRA_LOG_WARN(LogCategory::App, "The editor could not autosave the scene: {}", saved.error());
    }
    switch (m_asking) {
        case Asking::Nothing:
            return;
        case Asking::Unsaved:
            drawUnsaved(context);
            return;
        case Asking::Recover:
            drawRecover();
            return;
        case Asking::OpenDialog:
        case Asking::SaveDialog:
            drawDialog(context);
            return;
        case Asking::Error:
            drawError();
            return;
    }
}

void FilePrompts::drawUnsaved(EditorContext& context) {
    if (!beginModal(kUnsavedTitle)) {
        return;
    }
    const std::string question = std::format("Save the changes to {}?", sceneName(context.document));
    ImGui::TextUnformatted(question.c_str());
    ImGui::TextDisabled("Without saving, they are lost.");
    std::optional<Answer> chosen;
    if (ImGui::Button("Save")) {
        chosen = Answer::Save;
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't save")) {
        chosen = Answer::DontSave;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        chosen = Answer::Cancel;
    }
    if (chosen) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (chosen) {
        answer(*chosen);
    }
}

void FilePrompts::drawRecover() {
    if (!beginModal(kRecoverTitle)) {
        return;
    }
    const std::string where = m_thenPath.empty() ? std::string("a new scene") : m_thenPath;
    const std::string text = std::format("Unsaved work on {} was kept from the last session.", where);
    ImGui::TextUnformatted(text.c_str());
    std::optional<bool> recover;
    if (ImGui::Button("Recover it")) {
        recover = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(m_thenPath.empty() ? "Throw it away" : "Open the saved file")) {
        recover = false;
    }
    if (recover) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (!recover) {
        return;
    }
    m_asking = Asking::Nothing;
    if (*recover) {
        finishOpen(m_thenPath, true);
    } else if (m_thenPath.empty()) {
        m_files.discardRecovery({});
    } else {
        finishOpen(m_thenPath, false);
    }
}

void FilePrompts::drawDialog(EditorContext& context) {
    const bool saving = m_asking == Asking::SaveDialog;
    ImGui::SetNextWindowSize({ImGui::GetFontSize() * 36.0F, 0.0F}, ImGuiCond_Appearing);
    if (!beginModal(saving ? kSaveTitle : kOpenTitle)) {
        return;
    }
    const std::optional<std::string> picked = m_browser->draw();
    if (picked) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (!picked) {
        return;
    }
    m_asking = Asking::Nothing;
    const bool thenProceed = std::exchange(m_saveThen, false);
    if (picked->empty()) {
        m_then = Then::Nothing; // cancelled
        return;
    }
    if (!saving) {
        m_thenPath = *picked;
        m_then = Then::OpenPath;
        proceed();
        return;
    }
    if (const Result<void> saved = m_files.saveAs(*picked); !saved) {
        m_then = Then::Nothing;
        report("save", std::format("{}", saved.error()));
        return;
    }
    static_cast<void>(context);
    if (thenProceed) {
        proceed();
    }
}

void FilePrompts::drawError() {
    if (!beginModal(kErrorTitle)) {
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0F);
    ImGui::TextUnformatted(m_error.c_str());
    ImGui::PopTextWrapPos();
    const bool close = ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (close) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (close) {
        m_asking = Asking::Nothing;
    }
}

void addFileActions(EditorWindow& window, FilePrompts& prompts) {
    Actions& actions = window.actions();
    actions.add({.id = "file.new",
                 .label = "New scene",
                 .icon = Icon::NewFile,
                 .shortcut = {.key = ImGuiKey_N, .ctrl = true},
                 .run = [&prompts] { prompts.newScene(); }});
    actions.add({.id = "file.open",
                 .label = "Open...",
                 .icon = Icon::Open,
                 .shortcut = {.key = ImGuiKey_O, .ctrl = true},
                 .run = [&prompts] { prompts.openScene(); }});
    actions.add({.id = "file.save",
                 .label = "Save",
                 .icon = Icon::Save,
                 .shortcut = {.key = ImGuiKey_S, .ctrl = true},
                 .run = [&prompts] { prompts.save(); }});
    actions.add({.id = "file.saveAs",
                 .label = "Save as...",
                 .icon = Icon::Save,
                 .shortcut = {.key = ImGuiKey_S, .ctrl = true, .shift = true},
                 .run = [&prompts] { prompts.saveAs(); }});
    actions.add({.id = "file.quit",
                 .label = "Quit",
                 .icon = Icon::None,
                 .shortcut = {.key = ImGuiKey_Q, .ctrl = true},
                 .run = [&prompts] { prompts.quit(); },
                 .enabled = [&prompts] { return prompts.canQuit(); }});
    window.menus().insert(window.menus().begin(), Menu{.title = "File",
                                                       .items = {"file.new", "file.open", "", "file.save",
                                                                 "file.saveAs", "", "file.quit"}});
    for (Toolbar& toolbar : window.toolbars()) {
        if (toolbar.id == "main") {
            toolbar.items.insert(toolbar.items.begin(), {"file.new", "file.open", "file.save", ""});
        }
    }
}

} // namespace teserra::editor
