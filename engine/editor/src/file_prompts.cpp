#include <teserra/editor/file_prompts.hpp>

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "file_browser.hpp"

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace teserra::editor {

namespace {

constexpr std::string_view kUnsavedTitle = "Unsaved changes";
constexpr std::string_view kRecoverTitle = "Recover unsaved work";
constexpr std::string_view kOpenTitle = "Open scene";
constexpr std::string_view kSaveTitle = "Save scene as";
constexpr std::string_view kErrorTitle = "Something went wrong";

// The name a question uses for the document: its file's name, or "the new scene".
std::string sceneName(const Document& document) {
    const std::string_view path = document.path();
    if (path.empty()) {
        return "the new scene";
    }
    const usize slash = path.find_last_of("/\\");
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// A layer over everything else of the window, menus included.
constexpr i16 kDialogLayer = 200;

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

void FilePrompts::build(EditorContext& context, ecs::Entity root) {
    static_cast<void>(root); // the dialog is centered in the whole window, over the panels
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    const f32 padding = 12.0F;
    m_dialog =
        ui.column({}, Vec2{0.0F}, styles::kDialog, 0.0F, 8.0F, Vec4{padding, padding, padding, padding});
    scene::UiRect& rect = window.world().get<scene::UiRect>(m_dialog);
    rect = scene::UiRect::anchored({0.5F, 0.5F}, {0.0F, 0.0F}, {480.0F, 0.0F});
    rect.layer = kDialogLayer;
    rect.visible = false;
    rect.blocksInput = true;
    window.world().get<scene::UiContainer>(m_dialog).fitHeight = true;
    window.add<scene::UiModal>(m_dialog);
    ecs::World& world = window.world();
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_dismissCursor = world.resource<ecs::Events<scene::UiModalDismissed>>().latest();
    m_submitCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
}

ecs::Entity FilePrompts::dialogButton(usize index) const noexcept {
    return index < m_buttons.size() ? m_buttons[index] : ecs::Entity{};
}

void FilePrompts::show(EditorContext& context) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const EditorMetrics& metrics = ui.metrics();
    if (!m_body.isNull()) {
        world.destroy(m_body); // its rows go with it, in the transform system
    }
    m_body = {};
    m_buttons.clear();
    m_fileRows.clear();
    m_nameField = {};
    m_shown = m_asking;
    m_shownDirectory = m_browser->directory();
    world.get<scene::UiRect>(m_dialog).visible = m_asking != Asking::Nothing;
    if (m_asking == Asking::Nothing) {
        return;
    }
    m_body = ui.column(m_dialog, Vec2{0.0F}, styles::kDialog, 0.0F, 8.0F);
    world.get<scene::UiContainer>(m_body).fitHeight = true;
    const auto line = [&](std::string text, std::string_view style) {
        static_cast<void>(ui.text(m_body, std::move(text), style, {0.0F, metrics.rowHeight}));
    };
    std::vector<std::pair<std::string, std::string_view>> buttons;
    switch (m_asking) {
        case Asking::Nothing:
            return;
        case Asking::Unsaved:
            line(std::string(kUnsavedTitle), styles::kText);
            line(std::format("Save the changes to {}?", sceneName(context.document)), styles::kText);
            line("Without saving, they are lost.", styles::kTextMuted);
            buttons = {{"Save", styles::kButtonPrimary},
                       {"Don't save", styles::kButton},
                       {"Cancel", styles::kButton}};
            break;
        case Asking::Recover:
            line(std::string(kRecoverTitle), styles::kText);
            line(std::format("Unsaved work on {} was kept from the last session.",
                             m_thenPath.empty() ? std::string("a new scene") : m_thenPath),
                 styles::kText);
            buttons = {{"Recover it", styles::kButtonPrimary},
                       {m_thenPath.empty() ? "Throw it away" : "Open the saved file", styles::kButton}};
            break;
        case Asking::OpenDialog:
        case Asking::SaveDialog: {
            const bool saving = m_asking == Asking::SaveDialog;
            line(std::string(saving ? kSaveTitle : kOpenTitle), styles::kText);
            const ecs::Entity where = ui.row(m_body, {0.0F, metrics.rowHeight}, styles::kDialog, 0.0F, 6.0F);
            m_buttons.push_back(ui.button(where, "Up", styles::kButton, {48.0F, 0.0F}));
            const ecs::Entity path = ui.text(where, m_browser->directory(), styles::kTextMuted);
            window.add<scene::UiLayoutItem>(path, scene::UiLayoutItem{.grow = 1.0F});
            // The folders, then the scene files: twelve rows show, the rest scroll.
            const ecs::Entity files = ui.scrolling(m_body, styles::kPanel, 0.0F);
            world.get<scene::UiRect>(files).size.y = 12.0F * metrics.rowHeight;
            for (const std::string& folder : m_browser->folders()) {
                m_fileRows.push_back(ui.button(files, folder + "/", styles::kRow, {0.0F, metrics.rowHeight}));
            }
            for (const std::string& scene : m_browser->scenes()) {
                const ecs::Entity row = ui.button(files, scene, styles::kRow, {0.0F, metrics.rowHeight});
                window.add<scene::UiToggle>(row, scene::UiToggle{.on = scene == m_browser->name()});
                m_fileRows.push_back(row);
            }
            const ecs::Entity name = ui.row(m_body, {0.0F, metrics.rowHeight}, styles::kDialog);
            m_nameField = ui.textField(name, m_browser->name(), "File name");
            buttons = {{saving ? "Save" : "Open", styles::kButtonPrimary}, {"Cancel", styles::kButton}};
            break;
        }
        case Asking::Error:
            line(std::string(kErrorTitle), styles::kText);
            const ecs::Entity message =
                ui.text(m_body, m_error, styles::kTextError, {0.0F, 2.0F * metrics.rowHeight});
            world.get<scene::Text>(message).wrapWidth = 456.0F;
            buttons = {{"OK", styles::kButtonPrimary}};
            break;
    }
    const ecs::Entity row = ui.row(m_body, {0.0F, metrics.rowHeight + 4.0F}, styles::kDialog, 0.0F, 6.0F);
    static_cast<void>(ui.box(row, Vec2{0.0F}, styles::kDialog, 1.0F)); // the buttons at the right
    for (const auto& [label, style] : buttons) {
        m_buttons.push_back(ui.button(row, label, style, {112.0F, 0.0F}));
    }
    world.get<scene::UiModal>(m_dialog).firstFocus = m_buttons.back();
}

void FilePrompts::press(usize index) {
    const bool dialog = m_asking == Asking::OpenDialog || m_asking == Asking::SaveDialog;
    // A file dialog's first button goes up a folder; its others are Open or Save, then Cancel.
    if (dialog && index == 0) {
        m_browser->up();
        return;
    }
    const usize choice = dialog ? index - 1 : index;
    switch (m_asking) {
        case Asking::Nothing:
            return;
        case Asking::Unsaved:
            answer(choice == 0 ? Answer::Save : choice == 1 ? Answer::DontSave : Answer::Cancel);
            return;
        case Asking::Recover:
            m_asking = Asking::Nothing;
            if (choice == 0) {
                finishOpen(m_thenPath, true);
            } else if (m_thenPath.empty()) {
                m_files.discardRecovery({});
            } else {
                finishOpen(m_thenPath, false);
            }
            return;
        case Asking::OpenDialog:
        case Asking::SaveDialog:
            if (choice == 0) {
                if (m_browser->usable()) {
                    finishDialog(m_browser->picked());
                }
            } else {
                cancel();
            }
            return;
        case Asking::Error:
            m_asking = Asking::Nothing;
            return;
    }
}

void FilePrompts::cancel() {
    switch (m_asking) {
        case Asking::Unsaved:
            answer(Answer::Cancel);
            return;
        case Asking::OpenDialog:
        case Asking::SaveDialog:
            m_asking = Asking::Nothing;
            m_saveThen = false;
            m_then = Then::Nothing;
            return;
        case Asking::Nothing:
        case Asking::Recover: // the work is kept until it is answered
            return;
        case Asking::Error:
            m_asking = Asking::Nothing;
            return;
    }
}

void FilePrompts::finishDialog(const std::string& picked) {
    const bool saving = m_asking == Asking::SaveDialog;
    m_asking = Asking::Nothing;
    const bool thenProceed = std::exchange(m_saveThen, false);
    if (!saving) {
        m_thenPath = picked;
        m_then = Then::OpenPath;
        proceed();
        return;
    }
    if (const Result<void> saved = m_files.saveAs(picked); !saved) {
        m_then = Then::Nothing;
        report("save", std::format("{}", saved.error()));
        return;
    }
    if (thenProceed) {
        proceed();
    }
}

void FilePrompts::update(EditorContext& context) {
    if (context.app != nullptr) {
        m_app = context.app;
    }
    ecs::World& world = context.ui.scene().world();
    const f32 seconds = world.resource<scene::Time>().unscaledDeltaSeconds();
    if (const Result<bool> saved = m_files.autosave(static_cast<f64>(seconds)); !saved) {
        TESERRA_LOG_WARN(LogCategory::App, "The editor could not autosave the scene: {}", saved.error());
    }
    // What the user did with the modal that shows: its buttons, a file's row, Enter in the name, Escape.
    if (m_asking == m_shown && m_asking != Asking::Nothing) {
        std::optional<usize> pressed;
        world.resource<ecs::Events<scene::UiClicked>>().read(
            m_clickCursor, [&](const scene::UiClicked& click) {
                if (const auto button = std::ranges::find(m_buttons, click.entity);
                    button != m_buttons.end()) {
                    pressed = static_cast<usize>(button - m_buttons.begin());
                }
                const auto row = std::ranges::find(m_fileRows, click.entity);
                if (row == m_fileRows.end()) {
                    return;
                }
                const auto index = static_cast<usize>(row - m_fileRows.begin());
                const std::vector<std::string>& folders = m_browser->folders();
                if (index < folders.size()) {
                    m_browser->enter(folders[index]);
                } else if (index - folders.size() < m_browser->scenes().size()) {
                    const std::string& scene = m_browser->scenes()[index - folders.size()];
                    // A second click on the file picked opens it, or saves over it.
                    if (m_browser->name() == scene) {
                        finishDialog(m_browser->picked());
                    } else {
                        m_browser->name() = scene;
                        world.get<scene::UiTextInput>(m_nameField).text = scene;
                    }
                }
            });
        if (!m_nameField.isNull() && world.isAlive(m_nameField)) {
            m_browser->name() = world.get<scene::UiTextInput>(m_nameField).text;
            world.resource<ecs::Events<scene::UiTextSubmitted>>().read(
                m_submitCursor, [&](const scene::UiTextSubmitted& done) {
                    if (done.entity == m_nameField && m_browser->usable()) {
                        finishDialog(m_browser->picked());
                    }
                });
        }
        bool dismissed = false;
        world.resource<ecs::Events<scene::UiModalDismissed>>().read(
            m_dismissCursor,
            [&](const scene::UiModalDismissed& event) { dismissed = dismissed || event.entity == m_dialog; });
        if (pressed) {
            press(*pressed);
        } else if (dismissed) {
            cancel();
        }
        // A dialog file's buttons show what can be done: Open needs a scene file, Save a name.
        if (m_asking == m_shown && (m_asking == Asking::OpenDialog || m_asking == Asking::SaveDialog) &&
            m_buttons.size() > 1) {
            world.get<scene::UiButton>(m_buttons[1]).disabled = !m_browser->usable();
        }
    } else {
        m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
        m_dismissCursor = world.resource<ecs::Events<scene::UiModalDismissed>>().latest();
        m_submitCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
    }
    // A modal that a cancel closed while a question is open shows again: the question waits for its answer.
    if (m_asking != Asking::Nothing) {
        world.get<scene::UiRect>(m_dialog).visible = true;
    }
    if (m_asking != m_shown || m_browser->directory() != m_shownDirectory) {
        show(context);
    }
}

void addFileActions(EditorWindow& window, FilePrompts& prompts) {
    Actions& actions = window.actions();
    actions.add({.id = "file.new",
                 .label = "New scene",
                 .icon = Icon::NewFile,
                 .shortcut = {.key = platform::Key::N, .ctrl = true},
                 .run = [&prompts] { prompts.newScene(); },
                 .enabled = [&window] { return !window.isPlaying(); }});
    actions.add({.id = "file.open",
                 .label = "Open...",
                 .icon = Icon::Open,
                 .shortcut = {.key = platform::Key::O, .ctrl = true},
                 .run = [&prompts] { prompts.openScene(); },
                 .enabled = [&window] { return !window.isPlaying(); }});
    actions.add({.id = "file.save",
                 .label = "Save",
                 .icon = Icon::Save,
                 .shortcut = {.key = platform::Key::S, .ctrl = true},
                 .run = [&prompts] { prompts.save(); }});
    actions.add({.id = "file.saveAs",
                 .label = "Save as...",
                 .icon = Icon::Save,
                 .shortcut = {.key = platform::Key::S, .ctrl = true, .shift = true},
                 .run = [&prompts] { prompts.saveAs(); }});
    actions.add({.id = "file.quit",
                 .label = "Quit",
                 .icon = Icon::None,
                 .shortcut = {.key = platform::Key::Q, .ctrl = true},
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
