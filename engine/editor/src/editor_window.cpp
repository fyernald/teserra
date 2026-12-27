#include <teserra/editor/editor_window.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/assets.hpp>
#include <teserra/editor/panels/camera.hpp>
#include <teserra/editor/panels/console.hpp>
#include <teserra/editor/panels/game.hpp>
#include <teserra/editor/panels/inspector.hpp>
#include <teserra/editor/panels/outliner.hpp>
#include <teserra/editor/panels/profiler.hpp>
#include <teserra/editor/panels/tiles.hpp>
#include <teserra/editor/panels/timeline.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_dock.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <format>
#include <string>
#include <utility>

namespace teserra::editor {

namespace {

// The file name of `path`: what follows its last '/'.
std::string_view fileName(std::string_view path) noexcept {
    const usize slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// The id of the Window menu's action that shows the panel `title`.
std::string showPanelAction(std::string_view title) {
    return std::format("window.show.{}", title);
}

// A layer over the panels and their tabs, for the lists the menus open.
constexpr i16 kMenuLayer = UiBuilder::kPopupLayer;
// The room around the dock and between its panels, as in the design.
constexpr f32 kPanelGap = 4.0F;

// A container that takes the width of its children: a title of the menu bar, a button of a toolbar.
void fitWidth(scene::Scene& window, ecs::Entity entity, f32 sidePadding) {
    scene::UiContainer& container = window.world().get<scene::UiContainer>(entity);
    container.fitWidth = true;
    container.padding = Vec4{sidePadding, 0.0F, sidePadding, 0.0F};
}

} // namespace

EditorWindow::EditorWindow() = default;
EditorWindow::~EditorWindow() = default;

void EditorWindow::addPanel(std::unique_ptr<Panel> panel) {
    TESERRA_ASSERT(panel != nullptr && findPanel(panel->title()) == nullptr,
                   "The editor has a panel '{}' already", panel != nullptr ? panel->title() : "");
    TESERRA_ASSERT(!isBuilt(), "Panels are added before the window is built");
    m_panels.push_back(std::move(panel));
}

void EditorWindow::addOverlay(WindowPart& part) {
    TESERRA_ASSERT(!isBuilt(), "Overlays are added before the window is built");
    m_overlays.push_back(&part);
}

Panel* EditorWindow::findPanel(std::string_view title) noexcept {
    const auto found = std::ranges::find_if(
        m_panels, [&](const std::unique_ptr<Panel>& panel) { return panel->title() == title; });
    return found != m_panels.end() ? found->get() : nullptr;
}

std::string EditorWindow::documentStatus(const Document& document) {
    const std::string_view name =
        document.path().empty() ? std::string_view("Untitled") : fileName(document.path());
    return document.modified() ? std::format("{}, not saved", name) : std::format("{} saved", name);
}

std::string EditorWindow::clipboardText() const {
    if (m_app != nullptr && m_app->isInitialized()) {
        return m_app->window().clipboardText();
    }
    return m_clipboard;
}

void EditorWindow::setClipboardText(std::string text) {
    if (m_app != nullptr && m_app->isInitialized()) {
        m_app->window().setClipboardText(text);
    }
    m_clipboard = std::move(text);
}

// ---- the layout -----------------------------------------------------------------------------------------

scene::DockLayout EditorWindow::defaultLayout() const {
    const auto titlesIn = [this](DockArea area) {
        std::vector<std::string> titles;
        for (const std::unique_ptr<Panel>& panel : m_panels) {
            if (panel->area() == area) {
                titles.emplace_back(panel->title());
            }
        }
        return titles;
    };
    // The middle first, then the sides split off it: left, its lower half, right, and below the middle only.
    std::vector<std::string> center = titlesIn(DockArea::Center);
    scene::DockLayout layout(center);
    const scene::DockLayout::NodeId middle = layout.root();
    const auto beside = [&](DockArea area, scene::DockLayout::NodeId next, scene::DockSide side, f32 share) {
        std::optional<scene::DockLayout::NodeId> placed;
        const std::vector<std::string> titles = titlesIn(area);
        for (const std::string& title : titles) {
            if (placed) {
                layout.dockTab(title, *placed);
            } else if (layout.panels().empty()) {
                layout.dockTab(title, layout.root());
                placed = layout.root();
            } else if (layout.dockBeside(title, next, side, share)) {
                placed = layout.areaOf(title);
            }
        }
        if (placed) {
            layout.activate(titles.front()); // each area shows its first panel, as the middle does
        }
        return placed;
    };
    const std::optional<scene::DockLayout::NodeId> left =
        beside(DockArea::LeftTop, middle, scene::DockSide::Left, 0.2F);
    beside(DockArea::LeftBottom, left.value_or(middle),
           left ? scene::DockSide::Bottom : scene::DockSide::Left, left ? 0.4F : 0.2F);
    beside(DockArea::Right, middle, scene::DockSide::Right, 0.24F);
    beside(DockArea::Bottom, middle, scene::DockSide::Bottom, 0.28F);
    // The middle shows its first panel too.
    if (!center.empty()) {
        layout.activate(center.front());
    }
    return layout;
}

void EditorWindow::showPanel(std::string_view title) {
    if (!isBuilt()) {
        return;
    }
    scene::UiDock& dock = m_window->world().get<scene::UiDock>(m_dock);
    scene::DockLayout& layout = dock.layout;
    if (!layout.contains(title)) {
        // A closed panel goes back to the tabs of a panel of its own place in the default layout, or of the
        // first area there is.
        const Panel* panel = findPanel(title);
        std::optional<scene::DockLayout::NodeId> area;
        for (const std::unique_ptr<Panel>& other : m_panels) {
            if (panel != nullptr && other->area() == panel->area() && layout.contains(other->title())) {
                area = layout.areaOf(other->title());
                break;
            }
        }
        if (!area) {
            for (const scene::DockLayout::NodeId node : layout.nodes()) {
                if (const scene::DockLayout::Node* found = layout.node(node);
                    found != nullptr && found->kind == scene::DockLayout::Kind::Area) {
                    area = node;
                    break;
                }
            }
        }
        static_cast<void>(layout.dockTab(title, area.value_or(layout.root())));
        m_layoutChanged = true;
    }
    layout.activate(title);
    ++dock.revision;
}

const scene::DockLayout& EditorWindow::layout() const {
    TESERRA_ASSERT(isBuilt(), "The window is not built");
    return m_window->world().get<scene::UiDock>(m_dock).layout;
}

void EditorWindow::resetLayout() {
    m_pendingLayout = std::make_unique<scene::DockLayout>(defaultLayout());
    m_layoutChanged = true; // a layout of its own, saved as one the user made
}

std::string EditorWindow::saveLayout() const {
    if (m_pendingLayout != nullptr) {
        return m_pendingLayout->write();
    }
    return isBuilt() ? layout().write() : defaultLayout().write();
}

bool EditorWindow::loadLayout(std::string_view text) {
    Result<scene::DockLayout> read = scene::DockLayout::read(text);
    if (!read) {
        return false;
    }
    std::vector<std::string> known;
    std::string fallback;
    for (const std::unique_ptr<Panel>& panel : m_panels) {
        known.emplace_back(panel->title());
        if (fallback.empty() && panel->area() == DockArea::Center) {
            fallback = std::string(panel->title());
        }
    }
    read->keepOnly(known, fallback);
    m_pendingLayout = std::make_unique<scene::DockLayout>(std::move(*read));
    return true;
}

bool EditorWindow::takeLayoutChanged() noexcept {
    return std::exchange(m_layoutChanged, false);
}

// ---- building -------------------------------------------------------------------------------------------

void EditorWindow::build(scene::Scene& window, Document& document, const WindowOptions& options) {
    TESERRA_ASSERT(!isBuilt(), "The window is built once");
    m_window = &window;
    m_ui = std::make_unique<UiBuilder>(window, options.white, options.metrics);
    m_play = std::make_unique<PlaySession>(document, options.play);
    // The App gives every scene its theme each frame; the window keeps its own.
    if (!options.theme.isNull()) {
        m_window->world().resource<scene::UiThemeSettings>() = {.theme = options.theme, .keep = true};
    }
    ecs::World& world = window.world();
    world.resource<scene::UiSettings>().focusOnPress = true;
    m_chosenCursor = world.resource<ecs::Events<scene::UiMenuChosen>>().latest();
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_dockCursor = world.resource<ecs::Events<scene::UiDockChanged>>().latest();

    // The Window menu: a panel's item shows its tab, then the layout's reset.
    Menu windowMenu{.title = "Window", .items = {}};
    for (const std::unique_ptr<Panel>& panel : m_panels) {
        const std::string id = showPanelAction(panel->title());
        const std::string title(panel->title());
        if (m_actions.find(id) == nullptr) {
            m_actions.add({.id = id, .label = title, .run = [this, title] { showPanel(title); }});
        }
        windowMenu.items.push_back(id);
    }
    if (m_actions.find("window.resetLayout") != nullptr) {
        windowMenu.items.emplace_back();
        windowMenu.items.emplace_back("window.resetLayout");
    }

    const EditorMetrics& metrics = m_ui->metrics();
    m_root = m_ui->rect({}, scene::UiRect::filled(), styles::kWindow);
    window.add<scene::UiContainer>(m_root, scene::UiContainer{.kind = scene::UiLayoutKind::Vertical});

    const ecs::Entity bar = m_ui->row(m_root, {0.0F, metrics.menuBarHeight}, styles::kMenuBar, 0.0F, 2.0F,
                                      Vec4{4.0F, 0.0F, 4.0F, 0.0F});
    for (const Menu& menu : m_menus) {
        buildMenu(bar, menu);
    }
    buildMenu(bar, windowMenu);
    for (const Toolbar& toolbar : m_toolbars) {
        buildToolbar(m_root, toolbar);
    }

    // The panels sit a little in from the bars, with room between them (UiDock::barSize).
    const ecs::Entity dockRoom = m_ui->column(m_root, Vec2{0.0F}, styles::kWindow, 1.0F, 0.0F,
                                              Vec4{kPanelGap, kPanelGap, kPanelGap, kPanelGap});
    m_dock = m_ui->box(dockRoom, Vec2{0.0F}, styles::kWindow, 1.0F);
    window.add<scene::UiDock>(
        m_dock, scene::UiDock{.layout = m_pendingLayout != nullptr ? *m_pendingLayout : defaultLayout(),
                              .barSize = kPanelGap,
                              .textSize = metrics.fontSize,
                              .closableTabs = true, // the Window menu brings a closed panel back
                              .closeText = std::string(iconText(Icon::Close))});
    m_pendingLayout.reset();

    const ecs::Entity status = m_ui->row(m_root, {0.0F, metrics.statusBarHeight}, styles::kStatusBar, 0.0F,
                                         8.0F, Vec4{8.0F, 0.0F, 8.0F, 0.0F});
    m_statusLeft = m_ui->text(status, std::string(), styles::kTextMuted);
    world.add<scene::UiLayoutItem>(m_statusLeft, scene::UiLayoutItem{.grow = 1.0F});
    m_statusRight = m_ui->text(status, std::string(), styles::kTextMuted, {240.0F, 0.0F});

    const platform::Input noInput;
    EditorContext context{
        .document = document, .actions = m_actions, .ui = *m_ui, .input = noInput, .views = &m_views};
    for (const std::unique_ptr<Panel>& panel : m_panels) {
        const ecs::Entity room = m_ui->column({}, Vec2{0.0F}, styles::kPanel);
        window.world().get<scene::UiRect>(room) = scene::UiRect::filled();
        window.add<scene::UiDockPanel>(room, scene::UiDockPanel{.id = std::string(panel->title()),
                                                                .title = std::string(panel->title())});
        m_panelRoots.emplace_back(panel->title(), room);
        panel->build(context, room);
    }
    for (WindowPart* overlay : m_overlays) {
        overlay->build(context, m_root);
    }
}

void EditorWindow::buildMenu(ecs::Entity bar, const Menu& menu) {
    const EditorMetrics& metrics = m_ui->metrics();
    scene::Scene& window = *m_window;
    BuiltMenu built;
    built.title = m_ui->row(bar, Vec2{0.0F}, styles::kMenuTitle);
    fitWidth(window, built.title, 10.0F);
    window.add<scene::UiButton>(built.title);
    window.add<scene::UiToggle>(built.title);
    window.add<scene::UiMenu>(built.title, scene::UiMenu{.bar = bar});
    static_cast<void>(m_ui->text(built.title, menu.title, styles::kText, {0.0F, metrics.menuBarHeight}));
    window.add<scene::UiTextFit>(window.world().get<scene::Children>(built.title).entities.back());

    // The list: under the title, over everything; placeMenus() moves it under the title.
    usize rows = 0;
    usize separators = 0;
    for (const std::string& item : menu.items) {
        (item.empty() ? separators : rows) += 1;
    }
    const f32 height =
        (static_cast<f32>(rows) * metrics.rowHeight) + (static_cast<f32>(separators) * 9.0F) + 8.0F;
    built.list = m_ui->column({}, Vec2{0.0F}, styles::kMenuList, 0.0F, 0.0F, Vec4{4.0F, 4.0F, 4.0F, 4.0F});
    window.world().get<scene::UiRect>(built.list) = scene::UiRect{.anchorMin = Vec2{0.0F},
                                                                  .anchorMax = Vec2{0.0F},
                                                                  .pivot = Vec2{0.0F, 1.0F},
                                                                  .size = Vec2{metrics.menuWidth, height},
                                                                  .layer = kMenuLayer,
                                                                  .visible = false,
                                                                  .blocksInput = true};
    window.add<scene::UiMenuList>(built.list, scene::UiMenuList{.menu = built.title});
    u32 command = 0;
    for (const std::string& id : menu.items) {
        if (id.empty()) {
            // A line between groups of items.
            const ecs::Entity gap = m_ui->column(built.list, {0.0F, 9.0F}, styles::kMenuList, 0.0F, 0.0F,
                                                 Vec4{6.0F, 4.0F, 6.0F, 4.0F});
            static_cast<void>(m_ui->box(gap, {0.0F, 1.0F}, styles::kMenuBar));
            built.items.push_back({});
            ++command;
            continue;
        }
        const Action* action = m_actions.find(id);
        const ecs::Entity entity = m_ui->row(built.list, {0.0F, metrics.rowHeight}, styles::kMenuItem, 0.0F,
                                             8.0F, Vec4{8.0F, 0.0F, 8.0F, 0.0F});
        window.add<scene::UiButton>(entity);
        window.add<scene::UiMenuItem>(entity, scene::UiMenuItem{.menu = built.title, .command = command});
        const ecs::Entity label = m_ui->text(entity, action != nullptr ? action->label : id, styles::kText);
        window.add<scene::UiLayoutItem>(label, scene::UiLayoutItem{.grow = 1.0F});
        static_cast<void>(m_ui->text(entity,
                                     action != nullptr ? shortcutText(action->shortcut) : std::string(),
                                     styles::kTextMuted, {90.0F, 0.0F}));
        built.items.push_back({.action = id, .entity = entity});
        ++command;
    }
    m_builtMenus.push_back(std::move(built));
}

void EditorWindow::buildToolbar(ecs::Entity root, const Toolbar& toolbar) {
    const EditorMetrics& metrics = m_ui->metrics();
    scene::Scene& window = *m_window;
    const ecs::Entity row = m_ui->row(root, {0.0F, metrics.toolbarHeight}, styles::kToolbar, 0.0F, 2.0F,
                                      Vec4{6.0F, 4.0F, 6.0F, 4.0F});
    for (const std::string& id : toolbar.items) {
        if (id == "|") {
            static_cast<void>(m_ui->box(row, Vec2{0.0F}, styles::kToolbar, 1.0F));
            continue;
        }
        if (id.empty()) {
            static_cast<void>(m_ui->box(row, {1.0F, 0.0F}, styles::kMenuBar));
            continue;
        }
        const Action* action = m_actions.find(id);
        if (action == nullptr) {
            continue;
        }
        const f32 inner = metrics.toolbarHeight - 8.0F;
        const ecs::Entity button = m_ui->row(row, Vec2{0.0F}, styles::kToolButton, 0.0F, 6.0F);
        fitWidth(window, button,
                 action->icon != Icon::None && !toolbar.labels && !action->text ? 4.0F : 10.0F);
        window.add<scene::UiButton>(button);
        if (action->checked) {
            window.add<scene::UiToggle>(button);
        }
        if (action->icon != Icon::None) {
            static_cast<void>(m_ui->icon(button, action->icon, styles::kIcon, {inner, inner}));
        }
        ecs::Entity text{};
        if (action->icon == Icon::None || toolbar.labels || action->text) {
            text = m_ui->text(button, action->text ? action->text() : action->label, styles::kToolLabel,
                              {0.0F, inner});
            window.add<scene::UiTextFit>(text);
        }
        if (action->text || (action->icon != Icon::None && !toolbar.labels)) {
            m_ui->tooltip(button, action->label); // the label, when the button does not show it
        }
        m_tools.push_back({.action = id, .entity = button, .text = action->text ? text : ecs::Entity{}});
    }
}

// ---- every frame ----------------------------------------------------------------------------------------

void EditorWindow::update(Document& document, const platform::Input& input, engine::App* app) {
    TESERRA_ASSERT(isBuilt(), "The window is built before it is updated");
    m_app = app;
    ecs::World& world = m_window->world();
    // One unit of the window's UI is one point of the window, whatever its size: a tool's window shows more
    // as it grows, where a game's UI grows with it.
    if (const scene::UiScreen& screen = world.resource<scene::UiScreen>(); screen.windowSize.y > 0) {
        world.resource<scene::UiSettings>().referenceHeight = static_cast<f32>(screen.windowSize.y);
    }
    if (m_pendingLayout != nullptr) {
        scene::UiDock& dock = world.get<scene::UiDock>(m_dock);
        dock.layout = std::move(*m_pendingLayout);
        ++dock.revision;
        m_pendingLayout.reset();
    }
    world.resource<ecs::Events<scene::UiDockChanged>>().read(
        m_dockCursor, [this](const scene::UiDockChanged&) { m_layoutChanged = true; });

    runChosen();
    // A text field that has the keyboard takes the keys, shortcuts or not.
    const ecs::Entity focused = world.resource<scene::UiFocus>().focused;
    if (focused.isNull() || !world.isAlive(focused) || !world.has<scene::UiTextInput>(focused)) {
        m_actions.runShortcuts(input);
    }

    // While the game plays, the panels show its copy: the hierarchy and the inspector work on the running
    // game.
    m_play->update();
    EditorContext context{.document = m_play->shown(),
                          .actions = m_actions,
                          .ui = *m_ui,
                          .input = input,
                          .app = app,
                          .play = m_play.get(),
                          .views = &m_views};
    for (const std::unique_ptr<Panel>& panel : m_panels) {
        panel->update(context);
    }
    for (WindowPart* overlay : m_overlays) {
        overlay->update(context);
    }

    refreshStates();
    placeMenus();
    m_ui->setText(m_statusLeft, documentStatus(document));
    const usize selected = context.document.selection().size();
    m_ui->setText(m_statusRight, selected == 0   ? std::string()
                                 : selected == 1 ? std::string("1 entity selected")
                                                 : std::format("{} entities selected", selected));
}

void EditorWindow::runChosen() {
    ecs::World& world = m_window->world();
    world.resource<ecs::Events<scene::UiMenuChosen>>().read(
        m_chosenCursor, [this](const scene::UiMenuChosen& chosen) {
            for (const BuiltMenu& menu : m_builtMenus) {
                if (menu.title == chosen.menu && chosen.command < menu.items.size() &&
                    !menu.items[chosen.command].action.empty()) {
                    static_cast<void>(m_actions.run(menu.items[chosen.command].action));
                }
            }
        });
    world.resource<ecs::Events<scene::UiClicked>>().read(
        m_clickCursor, [this](const scene::UiClicked& click) {
            const auto tool = std::ranges::find(m_tools, click.entity, &Item::entity);
            if (tool != m_tools.end()) {
                static_cast<void>(m_actions.run(tool->action));
            }
        });
}

void EditorWindow::refreshStates() {
    ecs::World& world = m_window->world();
    const auto show = [&](const Item& item) {
        const Action* action = m_actions.find(item.action);
        if (action == nullptr || item.entity.isNull()) {
            return;
        }
        if (scene::UiButton* button = world.tryGet<scene::UiButton>(item.entity)) {
            button->disabled = action->enabled && !action->enabled();
        }
        if (scene::UiToggle* toggle = world.tryGet<scene::UiToggle>(item.entity);
            toggle != nullptr && action->checked) {
            toggle->on = action->checked();
        }
        if (action->text && !item.text.isNull()) {
            m_ui->setText(item.text, action->text());
        }
    };
    for (const BuiltMenu& menu : m_builtMenus) {
        for (const Item& item : menu.items) {
            show(item);
        }
    }
    for (const Item& item : m_tools) {
        show(item);
    }
}

void EditorWindow::placeMenus() {
    ecs::World& world = m_window->world();
    for (const BuiltMenu& menu : m_builtMenus) {
        const scene::UiResolved* title = world.tryGet<scene::UiResolved>(menu.title);
        if (title != nullptr) {
            // Its top left corner at the title's bottom left one; the list hangs down from there.
            world.get<scene::UiRect>(menu.list).position = title->rect.position;
        }
    }
}

// ---- for tests and tools --------------------------------------------------------------------------------

ecs::Entity EditorWindow::menuTitle(usize index) const noexcept {
    return index < m_builtMenus.size() ? m_builtMenus[index].title : ecs::Entity{};
}

ecs::Entity EditorWindow::menuItem(usize menu, std::string_view action) const noexcept {
    if (menu >= m_builtMenus.size()) {
        return {};
    }
    const auto found = std::ranges::find(m_builtMenus[menu].items, action, &Item::action);
    return found != m_builtMenus[menu].items.end() ? found->entity : ecs::Entity{};
}

ecs::Entity EditorWindow::toolButton(std::string_view action) const noexcept {
    const auto found = std::ranges::find(m_tools, action, &Item::action);
    return found != m_tools.end() ? found->entity : ecs::Entity{};
}

ecs::Entity EditorWindow::panelRoot(std::string_view title) const noexcept {
    const auto found = std::ranges::find(m_panelRoots, title, &std::pair<std::string, ecs::Entity>::first);
    return found != m_panelRoots.end() ? found->second : ecs::Entity{};
}

// ---- the standard actions and panels --------------------------------------------------------------------

void addStandardActions(EditorWindow& window, Document& document) {
    Actions& actions = window.actions();
    // While the game plays, the edits change its copy, with a history of its own that goes with it.
    const auto shown = [&window, &document]() -> Document& { return window.shownDocument(document); };
    const auto hasSelection = [shown] { return !shown().selection().empty(); };
    actions.add({.id = "edit.undo",
                 .label = "Undo",
                 .icon = Icon::Undo,
                 .shortcut = {.key = platform::Key::Z, .ctrl = true},
                 .run = [shown] { static_cast<void>(shown().undo()); },
                 .enabled = [shown] { return shown().canUndo(); }});
    actions.add({.id = "edit.redo",
                 .label = "Redo",
                 .icon = Icon::Redo,
                 .shortcut = {.key = platform::Key::Y, .ctrl = true},
                 .run = [shown] { static_cast<void>(shown().redo()); },
                 .enabled = [shown] { return shown().canRedo(); }});
    actions.add({.id = "edit.copy",
                 .label = "Copy",
                 .shortcut = {.key = platform::Key::C, .ctrl = true},
                 .run =
                     [shown, &window] {
                         Result<std::string> text = copyEntities(shown(), shown().selectedEntities());
                         if (text) {
                             window.setClipboardText(std::move(*text));
                         }
                     },
                 .enabled = hasSelection});
    actions.add({.id = "edit.paste",
                 .label = "Paste",
                 .shortcut = {.key = platform::Key::V, .ctrl = true},
                 .run = [shown, &window] {
                     const std::string text = window.clipboardText();
                     if (!text.empty()) {
                         static_cast<void>(pasteEntities(shown(), text));
                     }
                 }});
    actions.add(
        {.id = "edit.duplicate",
         .label = "Duplicate",
         .shortcut = {.key = platform::Key::D, .ctrl = true},
         .run = [shown] { static_cast<void>(duplicateEntities(shown(), shown().selectedEntities())); },
         .enabled = hasSelection});
    actions.add({.id = "edit.delete",
                 .label = "Delete",
                 .shortcut = {.key = platform::Key::Delete},
                 .run = [shown] { static_cast<void>(deleteEntities(shown(), shown().selectedEntities())); },
                 .enabled = hasSelection});
    actions.add({.id = "edit.selectAll",
                 .label = "Select all",
                 .shortcut = {.key = platform::Key::A, .ctrl = true},
                 .run = [shown] {
                     std::vector<u64> ids;
                     for (const OutlinerRow& row : outlinerRows(shown())) {
                         ids.push_back(row.id);
                     }
                     shown().select(std::span<const u64>(ids));
                 }});
    actions.add({.id = "create.entity",
                 .label = "Entity",
                 .icon = Icon::Add,
                 .shortcut = {.key = platform::Key::N, .ctrl = true, .shift = true},
                 .run = [shown] {
                     const std::vector<ecs::Entity> selected = shown().selectedEntities();
                     static_cast<void>(
                         createEntity(shown(), "Entity", selected.size() == 1 ? selected[0] : ecs::Entity{}));
                 }});
    actions.add({.id = "window.resetLayout", .label = "Reset layout", .icon = Icon::Layout, .run = [&window] {
                     window.resetLayout();
                 }});
    // The game, played in a copy of the scene that the panels show until it stops.
    const auto state = [&window] {
        const PlaySession* play = window.playSession();
        return play != nullptr ? play->state() : PlayState::Stopped;
    };
    actions.add({.id = "play.play",
                 .label = "Play",
                 .icon = Icon::Play,
                 .shortcut = {.key = platform::Key::P, .ctrl = true},
                 .run =
                     [&window] {
                         if (PlaySession* play = window.playSession()) {
                             if (const Result<void> played = play->play(); !played) {
                                 TESERRA_LOG_ERROR(LogCategory::App,
                                                   "The editor could not play the scene: {}", played.error());
                             }
                         }
                     },
                 .enabled = [state] { return state() != PlayState::Playing; },
                 .checked = [state] { return state() == PlayState::Playing; }});
    actions.add({.id = "play.pause",
                 .label = "Pause",
                 .icon = Icon::Pause,
                 .shortcut = {.key = platform::Key::P, .ctrl = true, .shift = true},
                 .run =
                     [&window] {
                         if (PlaySession* play = window.playSession()) {
                             play->pause();
                         }
                     },
                 .enabled = [state] { return state() == PlayState::Playing; },
                 .checked = [state] { return state() == PlayState::Paused; }});
    actions.add({.id = "play.step",
                 .label = "Step one frame",
                 .icon = Icon::Step,
                 .shortcut = {.key = platform::Key::P, .ctrl = true, .alt = true},
                 .run =
                     [&window] {
                         if (PlaySession* play = window.playSession()) {
                             play->step();
                         }
                     },
                 .enabled = [state] { return state() != PlayState::Stopped; }});
    actions.add({.id = "play.stop",
                 .label = "Stop",
                 .icon = Icon::Stop,
                 .run =
                     [&window] {
                         if (PlaySession* play = window.playSession()) {
                             play->stop();
                         }
                     },
                 .enabled = [state] { return state() != PlayState::Stopped; }});
    // How fast the game runs, in the steps of slowerSpeed() and fasterSpeed(), and back to real time.
    const auto setSpeed = [&window](f32 (*next)(f32)) {
        if (PlaySession* play = window.playSession()) {
            play->setSpeed(next(play->speed()));
        }
    };
    const auto speed = [&window] {
        const PlaySession* play = window.playSession();
        return play != nullptr ? play->speed() : 1.0F;
    };
    actions.add({.id = "play.slower",
                 .label = "Slower",
                 .icon = Icon::Slower,
                 .shortcut = {.key = platform::Key::Minus, .ctrl = true, .alt = true},
                 .run = [setSpeed] { setSpeed(slowerSpeed); },
                 .enabled = [speed] { return speed() > PlaySession::kMinSpeed; }});
    actions.add({.id = "play.speed",
                 .label = "Speed of the game: back to 1x",
                 .shortcut = {.key = platform::Key::Digit0, .ctrl = true, .alt = true},
                 .run = [setSpeed] { setSpeed([](f32) { return 1.0F; }); },
                 .text = [speed] { return speedText(speed()); }});
    actions.add({.id = "play.faster",
                 .label = "Faster",
                 .icon = Icon::Faster,
                 .shortcut = {.key = platform::Key::Equal, .ctrl = true, .alt = true},
                 .run = [setSpeed] { setSpeed(fasterSpeed); },
                 .enabled = [speed] { return speed() < PlaySession::kMaxSpeed; }});
    // The kind of scene the views edit: 2D, until there is a 3D editor.
    actions.add({.id = "view.2d", .label = "2D", .run = [] {}, .checked = [] { return true; }});
    actions.add({.id = "view.3d",
                 .label = "3D",
                 .run = [] {},
                 .enabled = [] { return false; },
                 .checked = [] { return false; }});

    std::vector<Menu>& menus = window.menus();
    menus.push_back({.title = "Edit",
                     .items = {"edit.undo", "edit.redo", "", "edit.copy", "edit.paste", "edit.duplicate",
                               "edit.delete", "", "edit.selectAll"}});
    menus.push_back({.title = "Create", .items = {"create.entity"}});
    // The two rows of the design: the commands as icons, then the kind of scene and what to make in it.
    window.toolbars().push_back(
        {.id = "main",
         .items = {"edit.undo", "edit.redo", "|", "play.play", "play.pause", "play.step", "play.stop", "",
                   "play.slower", "play.speed", "play.faster"}});
    window.toolbars().push_back(
        {.id = "mode",
         .items = {"view.2d", "view.3d", "", "create.entity", "|", "window.resetLayout"},
         .labels = true});
}

void addStandardPanels(EditorWindow& window) {
    window.addPanel(std::make_unique<OutlinerPanel>());
    auto viewport = std::make_unique<ViewportPanel>();
    addViewportActions(window, *viewport);
    window.addPanel(std::move(viewport));
    window.addPanel(std::make_unique<GamePanel>()); // a tab beside the viewport
    window.addPanel(std::make_unique<InspectorPanel>());
    window.addPanel(std::make_unique<CameraPanel>()); // a tab beside the inspector
    window.addPanel(std::make_unique<ConsolePanel>());
    window.addPanel(std::make_unique<ProfilerPanel>()); // a tab beside the console
    window.addPanel(std::make_unique<AssetsPanel>());
    window.addPanel(std::make_unique<TilesPanel>());    // the brush of the selected tilemap
    window.addPanel(std::make_unique<TimelinePanel>()); // the clip of the selected entity
}

} // namespace teserra::editor
