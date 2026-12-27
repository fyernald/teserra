#pragma once

// A tool that takes the viewport's left button from selecting and the transform handles (docs/architecture/
// editor.md#viewport, #1033): a tilemap brush paints where it is pressed and dragged. A panel that has such a
// tool puts it in the window's ActiveViewportTool resource; the viewport asks it whether it wants the mouse,
// hands it the mouse in world units every frame it does, and lets it draw over the scene. Panning and
// zooming stay the viewport's.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

namespace teserra::renderer {
class DebugDrawList;
} // namespace teserra::renderer

namespace teserra::editor {

class Document;

/// The mouse in the viewport this frame, in the scene's world units.
struct ViewPointer {
    /// The world point under the mouse.
    Vec2 world{0.0F};
    /// The world box the view shows: what a fill may reach.
    Aabb visible{};
    /// World units of one window unit, for lines kept a few pixels wide.
    f32 unit = 1.0F;
    /// Whether the mouse is over the view, with nothing of the window above it.
    bool over = false;
    /// The left button went down over the view this frame.
    bool pressed = false;
    /// The left button is held, since a press over the view.
    bool down = false;
    /// The left button was let go this frame, after a press over the view.
    bool released = false;
};

/// What takes the viewport's left button while it wants it.
class ViewportTool {
public:
    ViewportTool() = default;
    ViewportTool(const ViewportTool&) = delete;
    ViewportTool& operator=(const ViewportTool&) = delete;
    ViewportTool(ViewportTool&&) = delete;
    ViewportTool& operator=(ViewportTool&&) = delete;
    virtual ~ViewportTool() = default;

    /// Whether it takes the left button now, instead of the selection and the handles.
    [[nodiscard]] virtual bool takesPointer(Document& document) const = 0;
    /// Acts on the mouse: called every frame while takesPointer().
    virtual void pointer(Document& document, const ViewPointer& pointer) = 0;
    /// Draws what it shows over the scene, such as the cell under the mouse: called after pointer().
    virtual void draw(Document& document, renderer::DebugDrawList& lines,
                      const ViewPointer& pointer) const = 0;
};

/// The window's resource with the tool that takes the viewport's left button, or none. The panel of the tool
/// sets it and clears it before it goes; the viewport only reads it.
struct ActiveViewportTool {
    /// The tool, or nullptr.
    ViewportTool* tool = nullptr;
};

} // namespace teserra::editor
