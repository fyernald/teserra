#pragma once

// A panel of the editor's window (docs/architecture/editor.md#panels, ADR-0051): the outliner, the inspector,
// the viewport, the console and the panels a game or a later slice adds. A panel builds its entities once,
// inside the room the window's dock gives it, and updates them each frame from the document (retained, not
// redrawn), so a panel can be changed, replaced or left out alone. It knows nothing of the other panels.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>

#include <string_view>

namespace teserra::engine {
class App;
} // namespace teserra::engine

namespace teserra::platform {
class Input;
} // namespace teserra::platform

namespace teserra::scene {
class Scene;
} // namespace teserra::scene

namespace teserra::editor {

class Document;
class PlaySession;
class Actions;
class UiBuilder;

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

/// What a panel builds and updates with.
struct EditorContext {
    /// The scene being edited, its selection and its history: every change goes through it.
    Document& document;
    /// The commands of the editor, which menus, toolbars and shortcuts share.
    Actions& actions;
    /// Makes the entities of the window's scene, in its look.
    UiBuilder& ui;
    /// The keyboard, mouse and gamepads of the whole window this frame.
    const platform::Input& input;
    /// The App the editor runs in; nullptr in tests that run the window without one.
    engine::App* app = nullptr;
    /// The game played in the editor, whose copy `document` is while it plays; nullptr in a window that
    /// has none.
    PlaySession* play = nullptr;
};

/// Something of the window that builds its entities once and updates them every frame: a panel, or what is
/// shown over the whole window such as the dialogs of the files.
class WindowPart {
public:
    WindowPart() = default;
    WindowPart(const WindowPart&) = delete;
    WindowPart& operator=(const WindowPart&) = delete;
    WindowPart(WindowPart&&) = delete;
    WindowPart& operator=(WindowPart&&) = delete;
    virtual ~WindowPart() = default;

    /// Makes its entities under `root`, once, before the first update(): a panel's room in the dock, which a
    /// column fills, or the whole window for what is shown over it.
    virtual void build(EditorContext& context, ecs::Entity root) = 0;
    /// Brings its entities up to date with the document and acts on what the user did with them this frame
    /// (the window's events). Called every frame, after the window's UI systems ran and before its layout.
    virtual void update(EditorContext& context) = 0;
};

/// One docked panel of the editor.
class Panel : public WindowPart {
public:
    /// The title of its tab, unique in the editor: also what the Window menu lists and what the saved layout
    /// remembers it by.
    [[nodiscard]] virtual std::string_view title() const noexcept = 0;
    /// Where the default layout docks it.
    [[nodiscard]] virtual DockArea area() const noexcept = 0;
};

} // namespace teserra::editor
