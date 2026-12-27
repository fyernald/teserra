#pragma once

// The editor's window (docs/architecture/editor.md#the-window, ADR-0051): a menu bar, toolbars and a status
// bar around docked panels, all entities of a scene of the engine's UI, in the look of the editor's theme.
// What is in the menus and toolbars is data (Menu, Toolbar) that names actions, and every panel is its own
// object, so the window can be rearranged without touching the panels, and the panels without touching the
// window. The panels sit in a UiDock: their tabs are dragged to other areas or to an edge, and the layout is
// saved and read back.
//
//   scene::Scene& window = app.scenes().create("Editor");
//   editor::EditorWindow editor;
//   editor::addStandardActions(editor, document);
//   editor::addStandardPanels(editor);
//   editor.build(window, document, {.white = white, .theme = editor::loadEditorTheme(app.assets())});
//   app.run(window, {.update = [&](engine::App& app, f32) { editor.update(document, app.windowInput(), &app);
//   }});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/actions.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/play_session.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::renderer {
class Texture;
} // namespace teserra::renderer

namespace teserra::scene {
class Scene;
class UiTheme;
class DockLayout;
} // namespace teserra::scene

namespace teserra::editor {

/// A menu of the menu bar.
struct Menu {
    /// Its title: "File", "Edit".
    std::string title;
    /// The ids of its actions, in order; an empty id is a separator.
    std::vector<std::string> items;
};

/// A row of buttons under the menu bar.
struct Toolbar {
    /// Unique: what the window knows it by.
    std::string id;
    /// The ids of its actions, in order; an empty id is a separator. Actions after the id "|" are put at the
    /// right end of the row.
    std::vector<std::string> items;
    /// Whether a button shows its label beside its icon, as the design's second row does; otherwise an
    /// action with an icon shows the icon alone, and its label as a tip.
    bool labels = false;
};

/// How the window is built.
struct WindowOptions {
    /// The picture of every plain rect, tinted by the theme: the engine's white texture. A null one (tests
    /// without a device) draws nothing.
    assets::Asset<renderer::Texture> white{};
    /// The look; null leaves the scene's own theme (UiThemeSettings).
    assets::Asset<scene::UiTheme> theme{};
    /// The sizes.
    EditorMetrics metrics{};
    /// Adds a game's systems, events and resources to each copy of the scene that plays
    /// (PlaySession); empty plays with the engine's systems only.
    std::function<void(scene::Scene&)> play{};
};

/// The window of the editor.
class EditorWindow {
public:
    EditorWindow();
    ~EditorWindow();
    EditorWindow(const EditorWindow&) = delete;
    EditorWindow& operator=(const EditorWindow&) = delete;
    EditorWindow(EditorWindow&&) = delete;
    EditorWindow& operator=(EditorWindow&&) = delete;

    /// Adds `panel`, whose title must be new (asserted), before build(). The Window menu lists it.
    void addPanel(std::unique_ptr<Panel> panel);
    /// Adds something shown over the whole window, after the panels, such as the dialogs of FilePrompts. It
    /// must outlive the window.
    void addOverlay(WindowPart& part);
    /// The panel titled `title`, or nullptr.
    [[nodiscard]] Panel* findPanel(std::string_view title) noexcept;
    /// Every panel, in the order they were added.
    [[nodiscard]] std::span<const std::unique_ptr<Panel>> panels() const noexcept { return m_panels; }
    /// The commands that menus, toolbars and shortcuts run.
    [[nodiscard]] Actions& actions() noexcept { return m_actions; }
    /// The menus of the menu bar, left to right, before build(). A Window menu that lists the panels, and the
    /// action "window.resetLayout" if there is one, comes after them.
    [[nodiscard]] std::vector<Menu>& menus() noexcept { return m_menus; }
    /// The toolbars, top to bottom, before build().
    [[nodiscard]] std::vector<Toolbar>& toolbars() noexcept { return m_toolbars; }

    /// Makes the window's entities in `window`, once: it fills the scene's UI. Sets the theme of the scene
    /// and makes the mouse give the keys only to a widget it presses (UiSettings::focusOnPress), as a tool's
    /// window does. The panels are docked as the default layout places them (Panel::area()), or as a layout
    /// given to loadLayout() before.
    void build(scene::Scene& window, Document& document, const WindowOptions& options = {});
    /// Acts on what the user did this frame and brings the window up to date: runs the menu items and
    /// toolbar buttons pressed and the shortcuts of `input` (not while a text field has the keyboard), greys
    /// out what cannot run, shows what is on, updates every panel and overlay, and the status bar. Call it
    /// every frame after the window scene's PreUpdate (an App's update callback). `app` can be nullptr, as in
    /// tests.
    void update(Document& document, const platform::Input& input, engine::App* app = nullptr);
    /// Whether build() ran.
    [[nodiscard]] bool isBuilt() const noexcept { return m_window != nullptr; }

    /// The game played in the window: Play, Pause, Step and Stop run it. Null before build().
    [[nodiscard]] PlaySession* playSession() noexcept { return m_play.get(); }
    /// Whether a copy of the scene plays or is paused, so the panels show it.
    [[nodiscard]] bool isPlaying() const noexcept {
        return m_play != nullptr && m_play->state() != PlayState::Stopped;
    }
    /// The document the panels show and the edits change: the copy while the game plays, `edited` otherwise.
    [[nodiscard]] Document& shownDocument(Document& edited) noexcept {
        return m_play != nullptr ? m_play->shown() : edited;
    }

    /// Docks every panel where the default layout places it, from the next frame.
    void resetLayout();
    /// Where the panels are docked and how big they are, as text for the editor's own settings file.
    [[nodiscard]] std::string saveLayout() const;
    /// Docks the panels as saveLayout() wrote it: panels it does not know are left out, and panels it lacks
    /// go where the default layout puts the viewport. Returns false, keeping the layout, for text that is no
    /// layout.
    bool loadLayout(std::string_view layout);
    /// Shows the panel `title` in its area, as the Window menu does: a closed panel goes back into the tabs
    /// of a panel of its place in the default layout. Does nothing before build().
    void showPanel(std::string_view title);
    /// The layout the panels are docked in.
    [[nodiscard]] const scene::DockLayout& layout() const;
    /// Whether the user changed the layout since the last call (moved a tab or a bar, or reset it): a program
    /// saves it then, as LayoutFile does.
    [[nodiscard]] bool takeLayoutChanged() noexcept;

    /// The text on the system clipboard, through the App of the last update(); without one, what
    /// setClipboardText() put there.
    [[nodiscard]] std::string clipboardText() const;
    /// Puts `text` on the system clipboard, through the App of the last update(), and keeps it.
    void setClipboardText(std::string text);

    /// The text the status bar shows on the left: "arena.tscene saved", "arena.tscene, not saved".
    [[nodiscard]] static std::string documentStatus(const Document& document);

    /// The title of menu `index` of the menu bar, a UiMenu, for tests and tools; null before build().
    [[nodiscard]] ecs::Entity menuTitle(usize index) const noexcept;
    /// The item of menu `menu` that runs `action`, a UiMenuItem; null if it has none.
    [[nodiscard]] ecs::Entity menuItem(usize menu, std::string_view action) const noexcept;
    /// The button of a toolbar that runs `action`; null if there is none.
    [[nodiscard]] ecs::Entity toolButton(std::string_view action) const noexcept;
    /// The column a panel builds in, under its dock's tab; null before build() or for no such panel.
    [[nodiscard]] ecs::Entity panelRoot(std::string_view title) const noexcept;
    /// The text of the status bar's left side.
    [[nodiscard]] ecs::Entity statusText() const noexcept { return m_statusLeft; }

private:
    struct Item {
        std::string action; // empty for a separator
        ecs::Entity entity{};
        ecs::Entity text{}; // the words of a toolbar button whose action has a text()
    };
    struct BuiltMenu {
        ecs::Entity title{};
        ecs::Entity list{};
        std::vector<Item> items;
    };

    [[nodiscard]] scene::DockLayout defaultLayout() const;
    void buildMenuBar(ecs::Entity root);
    void buildMenu(ecs::Entity bar, const Menu& menu);
    void buildToolbar(ecs::Entity root, const Toolbar& toolbar);
    void runChosen();
    void refreshStates();
    void placeMenus();

    scene::Scene* m_window = nullptr;
    std::unique_ptr<UiBuilder> m_ui;
    std::unique_ptr<PlaySession> m_play;
    SceneViews m_views;
    Actions m_actions;
    std::vector<Menu> m_menus;
    std::vector<Toolbar> m_toolbars;
    std::vector<std::unique_ptr<Panel>> m_panels;
    std::vector<WindowPart*> m_overlays;
    std::vector<BuiltMenu> m_builtMenus;
    std::vector<Item> m_tools;
    std::vector<std::pair<std::string, ecs::Entity>> m_panelRoots;
    ecs::Entity m_root{};
    ecs::Entity m_dock{};
    ecs::Entity m_statusLeft{};
    ecs::Entity m_statusRight{};
    std::unique_ptr<scene::DockLayout> m_pendingLayout;
    ecs::EventCursor m_chosenCursor;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_dockCursor;
    engine::App* m_app = nullptr;
    std::string m_clipboard;
    bool m_layoutChanged = false;
};

/// Adds the actions every editor has to `window`, and puts them in its menus and its main toolbar: undo and
/// redo, copy, paste, duplicate and delete of the selection, a new entity, selecting all, and resetting the
/// layout. The actions edit `document`, which must outlive the window. Copy and paste use the system's
/// clipboard through the App the window is updated with.
void addStandardActions(EditorWindow& window, Document& document);

/// Adds the panels every editor has to `window`: the outliner, the inspector, the viewport, the game and the
/// console, with the actions of the viewport's tools (addViewportActions()). Call it after
/// addStandardActions(), whose toolbar and menus the tools join.
void addStandardPanels(EditorWindow& window);

} // namespace teserra::editor
