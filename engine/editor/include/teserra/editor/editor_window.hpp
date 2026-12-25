#pragma once

// The editor's window (docs/architecture/editor.md#the-window, #1022): a menu bar, toolbars and a status bar
// around docked panels, in the look of a Theme. What is in the menus and toolbars is data (Menu, Toolbar)
// that names actions, and every panel is its own object, so the window can be rearranged without touching the
// panels, and the panels without touching the window.
//
//   editor::EditorWindow window;                       // the dark theme
//   editor::addStandardActions(window, document);
//   editor::addStandardPanels(window);
//   window.prepare(&app.mounts());                     // before the first frame
//   // every frame, inside the App's ImGui frame:
//   window.draw(document, &app);

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/editor/actions.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/theme.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {
class MountTable;
} // namespace teserra::assets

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
};

/// The window of the editor.
class EditorWindow {
public:
    /// A window in the look of `theme`, with no panels, actions, menus or toolbars yet.
    explicit EditorWindow(Theme theme = Theme::dark());

    /// Adds `panel`, whose title must be new (asserted). The Window menu lists it.
    void addPanel(std::unique_ptr<Panel> panel);
    /// Adds something drawn over the whole window after the panels every frame, such as the questions and
    /// dialogs of FilePrompts. It must outlive the window's frames.
    void addOverlay(std::function<void(EditorContext&)> draw);
    /// The panel titled `title`, or nullptr.
    [[nodiscard]] Panel* findPanel(std::string_view title) noexcept;
    /// Every panel, in the order they were added.
    [[nodiscard]] std::span<const std::unique_ptr<Panel>> panels() const noexcept { return m_panels; }

    /// The commands that menus, toolbars and shortcuts run.
    [[nodiscard]] Actions& actions() noexcept { return m_actions; }
    /// The menus of the menu bar, left to right. A Window menu that lists the panels, and the action
    /// "window.resetLayout" if there is one, comes after them.
    [[nodiscard]] std::vector<Menu>& menus() noexcept { return m_menus; }
    /// The toolbars, top to bottom.
    [[nodiscard]] std::vector<Toolbar>& toolbars() noexcept { return m_toolbars; }

    /// The look.
    [[nodiscard]] const Theme& theme() const noexcept { return m_theme; }
    /// Sets up the current ImGui context for the window, once, before its first frame: turns docking on, and
    /// loads the theme's font of text through `mounts` (when given) as ImGui's default. Fails, with docking
    /// on and ImGui's own font, if the font cannot be read or is no font.
    Result<void> prepare(const assets::MountTable* mounts);
    /// Changes the look from the next frame.
    void setTheme(Theme theme);

    /// Draws the whole window inside the current ImGui frame, after prepare(): the menu bar, the toolbars,
    /// the status bar, a dock space over the rest and every open panel in it, and runs the shortcuts pressed.
    /// The first frame, and the first after resetLayout(), docks the panels as the default layout places them
    /// (Panel::area()). Applies the theme to ImGui's style when it changed. `app` can be nullptr, as in
    /// tests.
    void draw(Document& document, engine::App* app = nullptr);

    /// Docks every panel where the default layout places it, from the next frame.
    void resetLayout() noexcept { m_layoutBuilt = false; }
    /// Where the panels are docked and how big they are, as ImGui's settings text, for the editor's own
    /// settings file.
    [[nodiscard]] std::string saveLayout() const;
    /// Docks the panels as saveLayout() wrote it, instead of the default layout. Call it before the first
    /// draw().
    void loadLayout(std::string_view layout);

    /// The text the status bar shows on the left: "arena.tscene saved", "arena.tscene, not saved".
    [[nodiscard]] static std::string documentStatus(const Document& document);

private:
    void drawMenuBar(EditorContext& context);
    void drawToolbar(const Toolbar& toolbar, EditorContext& context);
    void drawStatusBar(EditorContext& context);
    void buildDefaultLayout(unsigned int dockSpace);
    void drawButton(const Action& action);

    Theme m_theme;
    bool m_themeApplied = false;
    bool m_layoutBuilt = false;
    Actions m_actions;
    std::vector<Menu> m_menus;
    std::vector<Toolbar> m_toolbars;
    std::vector<std::unique_ptr<Panel>> m_panels;
    std::vector<std::function<void(EditorContext&)>> m_overlays;
};

/// Adds the actions every editor has to `window`, and puts them in its menus and its main toolbar: undo and
/// redo, copy, paste, duplicate and delete of the selection, a new entity, selecting all, and resetting the
/// layout. The actions edit `document`, which must outlive the window.
void addStandardActions(EditorWindow& window, Document& document);

/// Adds the panels every editor has to `window`: the outliner, the inspector, the viewport and the console,
/// with the actions of the viewport's tools (addViewportActions()). Call it after addStandardActions(), whose
/// toolbar and menus the tools join.
void addStandardPanels(EditorWindow& window);

} // namespace teserra::editor
