#pragma once

// The viewport (docs/architecture/editor.md#viewport, #1022): the scene drawn in a part of the window through
// the editor's own camera (the App's GameView, #1020), panned with the middle or right mouse button, zoomed
// with the wheel around the mouse, with a grid. Clicks and boxes select; the handles of the move, rotate and
// scale tools change the selection, snapping to steps or to the art's pixels. The math is in ViewCamera and
// view_tools.hpp, which need no ImGui.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/view_tools.hpp>
#include <teserra/scene/render_extraction.hpp>

namespace teserra::editor {

/// The editor's camera of a 2D view: where it looks and how much it shows.
struct ViewCamera {
    /// The world point at the middle of the view.
    Vec2 center{0.0F};
    /// How many world units the view shows from top to bottom.
    f32 height = 10.0F;

    /// The smallest and largest heights zoom() goes to.
    static constexpr f32 kMinHeight = 0.05F;
    /// The largest height zoom() goes to.
    static constexpr f32 kMaxHeight = 100000.0F;

    /// The world point under `pixel` of a view of `viewSize` pixels, with y up in the world and down in the
    /// view.
    [[nodiscard]] Vec2 toWorld(Vec2 pixel, Vec2 viewSize) const noexcept;
    /// The pixel of the view where the world point `world` is.
    [[nodiscard]] Vec2 toPixel(Vec2 world, Vec2 viewSize) const noexcept;
    /// Moves the view by `pixels`, as the mouse dragged it: the world under the mouse stays under it.
    void pan(Vec2 pixels, Vec2 viewSize) noexcept;
    /// Zooms by `notches` of the wheel (positive: closer), keeping the world point under `pixel` where it is.
    void zoom(f32 notches, Vec2 pixel, Vec2 viewSize) noexcept;
    /// The view as the App's tool view: an orthographic camera at the center.
    [[nodiscard]] scene::ToolView toolView() const;
};

/// The step of the grid for a view that shows `height` world units in `pixels` pixels: a power of ten, or two
/// or five of one, so the lines are at least `minPixels` apart.
[[nodiscard]] f32 gridStep(f32 height, f32 pixels, f32 minPixels = 12.0F) noexcept;

/// The viewport panel.
class ViewportPanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Viewport"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Center; }
    void draw(EditorContext& context) override;
    [[nodiscard]] int windowFlags() const noexcept override;

    /// The editor's camera.
    [[nodiscard]] ViewCamera& camera() noexcept { return m_camera; }
    /// Whether the grid is drawn.
    [[nodiscard]] bool& showGrid() noexcept { return m_showGrid; }
    /// The tool that drags in the view.
    [[nodiscard]] ViewTool tool() const noexcept { return m_tool; }
    /// Changes the tool; a drag underway goes on with the old one.
    void setTool(ViewTool tool) noexcept { m_tool = tool; }
    /// What drags snap to.
    [[nodiscard]] Snapping& snapping() noexcept { return m_snapping; }

private:
    void drawBar(EditorContext& context);
    void drawGrid(Vec2 origin, Vec2 size, const Theme& theme) const;
    void drawSelection(EditorContext& context, Vec2 origin, Vec2 size, ToolHandle hovered) const;
    void handleMouse(EditorContext& context, Vec2 origin, Vec2 size);

    ViewCamera m_camera{};
    bool m_showGrid = true;
    ViewTool m_tool = ViewTool::Move;
    Snapping m_snapping{};
    HandleSizes m_handles{};
    TransformDrag m_drag;
    bool m_pressed = false; // the left button went down on the view, outside a handle
    Vec2 m_pressedAt{0.0F};
};

class EditorWindow;

/// Adds the actions of `viewport`'s tools to `window` (the select, move, rotate and scale tools on Q, W, E
/// and R, snapping and the grid) and puts them on its main toolbar. Both must outlive the actions.
void addViewportActions(EditorWindow& window, ViewportPanel& viewport);

} // namespace teserra::editor
