#include <teserra/editor/project_settings.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace teserra::editor {

namespace {

// Over the panels and their menus, as the file dialogs are.
constexpr i16 kDialogLayer = 200;
// The largest window a project asks for, in pixels.
constexpr f64 kLargestWindow = 16384.0;

Result<engine::ProjectSettings> readSettings(const assets::MountTable& files, std::string_view path) {
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, files.readFile(path));
    const auto* first = reinterpret_cast<const char*>(bytes.data()); // NOLINT(*-reinterpret-cast)
    return engine::parseProject(std::string_view(first, bytes.size()));
}

} // namespace

void ProjectSettingsWindow::build(EditorContext& context, ecs::Entity root) {
    static_cast<void>(root); // the window is centered in the whole editor, over the panels
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = 12.0F;
    m_dialog =
        ui.column({}, Vec2{0.0F}, styles::kDialog, 0.0F, 8.0F, Vec4{padding, padding, padding, padding});
    scene::UiRect& rect = world.get<scene::UiRect>(m_dialog);
    rect = scene::UiRect::anchored({0.5F, 0.5F}, {0.0F, 0.0F}, {480.0F, 0.0F});
    rect.layer = kDialogLayer;
    rect.visible = false;
    rect.blocksInput = true;
    world.get<scene::UiContainer>(m_dialog).fitHeight = true;
    window.add<scene::UiModal>(m_dialog);

    static_cast<void>(ui.text(m_dialog, "Project settings", styles::kText, {0.0F, metrics.rowHeight}));
    const auto row = [&](std::string_view label, std::string tip) {
        const ecs::Entity line =
            ui.row(m_dialog, {0.0F, metrics.rowHeight}, styles::kDialog, 0.0F, metrics.padding);
        const ecs::Entity words = ui.text(line, std::string(label), styles::kTextMuted, {120.0F, 0.0F});
        ui.tooltip(words, std::move(tip));
        return line;
    };
    m_name =
        ui.textField(row("Name", "The game's name: its window's title and its program's name"), {}, "Name");
    const ecs::Entity size = row("Window", "The size of the game's window in pixels, width and height");
    m_width = ui.numberField(size, 1280.0F, 0, 1.0F);
    m_height = ui.numberField(size, 720.0F, 0, 1.0F);
    for (const ecs::Entity field : {m_width, m_height}) {
        scene::UiNumberField& number = world.get<scene::UiNumberField>(field);
        number.min = 1.0;
        number.max = kLargestWindow;
    }
    m_resizable = ui.check(row("Resizable", "Whether the player can resize the game's window"), true);
    m_firstScene = ui.textField(row("First scene", "The scene the game starts with, an assets:// path"), {},
                                "assets://levels/first.tscene");
    m_saveFolder = ui.textField(row("Save folder", "The name of the game's folder for saves and settings"),
                                {}, "None: the game saves nothing");
    m_status = ui.text(m_dialog, std::string(), styles::kTextMuted, {0.0F, metrics.rowHeight});
    const ecs::Entity buttons = ui.row(m_dialog, {0.0F, metrics.rowHeight}, styles::kDialog, 0.0F, 8.0F);
    const ecs::Entity gap = ui.space(buttons, Vec2{0.0F});
    window.add<scene::UiLayoutItem>(gap, scene::UiLayoutItem{.grow = 1.0F});
    m_apply = ui.button(buttons, "Apply", styles::kButtonPrimary, {96.0F, 0.0F});
    m_close = ui.button(buttons, "Close", styles::kButton, {96.0F, 0.0F});
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_dismissCursor = world.resource<ecs::Events<scene::UiModalDismissed>>().latest();
}

bool ProjectSettingsWindow::load(EditorContext& context) {
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    Document& document = context.document;
    m_loadedRevision = document.revision();
    const assets::MountTable* files = document.options().files;
    if (files == nullptr) {
        ui.setText(m_status, "The editor has no project files to read.");
        return false;
    }
    const Result<engine::ProjectSettings> project = readSettings(*files, m_path);
    if (!project) {
        ui.setText(m_status, std::format("The project file does not read: {}", project.error().message));
        return false;
    }
    world.get<scene::UiTextInput>(m_name).text = project->name;
    world.get<scene::UiNumberField>(m_width).value = project->windowSize.x;
    world.get<scene::UiNumberField>(m_height).value = project->windowSize.y;
    world.get<scene::UiToggle>(m_resizable).on = project->resizable;
    world.get<scene::UiTextInput>(m_firstScene).text = project->firstScene;
    world.get<scene::UiTextInput>(m_saveFolder).text = project->userDataName;
    return true;
}

Result<void> ProjectSettingsWindow::apply(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    Document& document = context.document;
    const assets::MountTable* files = document.options().files;
    if (files == nullptr) {
        return fail(ErrorCode::NotFound, Module::Editor, "The editor has no project files to write");
    }
    // What the fields do not hold, such as the assets folder, stays as the file has it.
    TESERRA_TRY_ASSIGN(engine::ProjectSettings project, readSettings(*files, m_path));
    project.name = world.get<scene::UiTextInput>(m_name).text;
    project.windowSize =
        UVec2{static_cast<u32>(std::lround(world.get<scene::UiNumberField>(m_width).value)),
              static_cast<u32>(std::lround(world.get<scene::UiNumberField>(m_height).value))};
    project.resizable = world.get<scene::UiToggle>(m_resizable).on;
    project.firstScene = world.get<scene::UiTextInput>(m_firstScene).text;
    project.userDataName = world.get<scene::UiTextInput>(m_saveFolder).text;
    // The file is written only as it reads back: a wrong setting is named and nothing changes.
    std::string text = engine::writeProject(project);
    TESERRA_TRY(engine::parseProject(text));
    TESERRA_TRY(document.changeFile("Edit project settings", m_path, std::move(text)));
    m_loadedRevision = document.revision();
    return {};
}

void ProjectSettingsWindow::update(EditorContext& context) {
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    if (m_wantOpen != m_shown) {
        m_shown = m_wantOpen;
        world.get<scene::UiRect>(m_dialog).visible = m_shown;
        if (m_shown) {
            ui.setText(m_status, std::string());
            static_cast<void>(load(context));
        }
        m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
        m_dismissCursor = world.resource<ecs::Events<scene::UiModalDismissed>>().latest();
        return;
    }
    if (!m_shown) {
        return;
    }
    // An undo or a redo of the file shows in the fields, unless one of them is being typed into.
    const ecs::Entity focused = world.resource<scene::UiFocus>().focused;
    const std::array fields{m_name, m_firstScene, m_saveFolder, m_width, m_height};
    const bool typing = std::ranges::find(fields, focused) != fields.end();
    if (context.document.revision() != m_loadedRevision && !typing) {
        static_cast<void>(load(context));
    }
    bool applied = false;
    bool closed = false;
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        applied = applied || click.entity == m_apply;
        closed = closed || click.entity == m_close;
    });
    world.resource<ecs::Events<scene::UiModalDismissed>>().read(
        m_dismissCursor,
        [&](const scene::UiModalDismissed& event) { closed = closed || event.entity == m_dialog; });
    if (applied) {
        const Result<void> written = apply(context);
        ui.setText(m_status, written ? std::string("Saved to the project file.")
                                     : std::format("Not saved: {}", written.error().message));
    }
    if (closed) {
        close();
    }
}

void addProjectSettingsAction(EditorWindow& window, ProjectSettingsWindow& settings) {
    window.actions().add(
        {.id = "project.settings",
         .label = "Project",
         .icon = Icon::File,
         .run = [&settings] { settings.open(); },
         .enabled = [&window, &settings] { return !settings.path().empty() && !window.isPlaying(); }});
    for (Toolbar& toolbar : window.toolbars()) {
        if (toolbar.id == "mode") {
            const auto end = std::ranges::find(toolbar.items, std::string("|"));
            toolbar.items.insert(end, {"", "project.settings"});
        }
    }
    for (Menu& menu : window.menus()) {
        if (menu.title == "Edit") {
            menu.items.insert(menu.items.end(), {"", "project.settings"});
        }
    }
}

} // namespace teserra::editor
