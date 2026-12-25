#pragma once

// A panel of the editor's window (docs/architecture/editor.md#panels, #1022): the outliner, the inspector,
// the viewport, the console and the panels a game or a later slice adds. Each draws one docked ImGui window
// from what an EditorContext gives it and knows nothing of the others, so a panel can be changed, replaced or
// left out alone.

#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::engine {
class App;
} // namespace teserra::engine

namespace teserra::editor {

class Document;
class Actions;
struct Theme;

/// Where the default layout docks a panel, as the first design places them.
enum class DockArea : u8 {
    /// Left, above: the outliner and the layers.
    LeftTop,
    /// Left, below: what can be created, prefabs and painting.
    LeftBottom,
    /// The middle: the viewport and its tabs.
    Center,
    /// Right: the inspector and the settings of the scene.
    Right,
    /// Below the viewport: the assets, the console, the sequencer and the profiler.
    Bottom,
};

/// What a panel draws with.
struct EditorContext {
    /// The scene being edited, its selection and its history: every change goes through it.
    Document& document;
    /// The look.
    const Theme& theme;
    /// The commands of the editor, which menus, toolbars and shortcuts share.
    Actions& actions;
    /// The App the editor runs in; nullptr in tests that draw the window without one.
    engine::App* app = nullptr;
};

/// One docked window of the editor.
class Panel {
public:
    Panel() = default;
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    Panel(Panel&&) = delete;
    Panel& operator=(Panel&&) = delete;
    virtual ~Panel() = default;

    /// The title of its window, unique in the editor: also what the Window menu lists and what the saved
    /// layout remembers it by.
    [[nodiscard]] virtual std::string_view title() const noexcept = 0;
    /// Where the default layout docks it.
    [[nodiscard]] virtual DockArea area() const noexcept = 0;
    /// Draws its contents, between the ImGui::Begin() and End() of its window.
    virtual void draw(EditorContext& context) = 0;
    /// ImGui window flags of its window, such as ImGuiWindowFlags_NoScrollbar; 0 for none.
    [[nodiscard]] virtual int windowFlags() const noexcept { return 0; }

    /// Whether its window is open; the Window menu and the window's close button change it.
    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    /// Opens or closes its window.
    void setOpen(bool open) noexcept { m_open = open; }
    /// For ImGui::Begin(), which closes the window through it.
    [[nodiscard]] bool* openFlag() noexcept { return &m_open; }

private:
    bool m_open = true;
};

} // namespace teserra::editor
