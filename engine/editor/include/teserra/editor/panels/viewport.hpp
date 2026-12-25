#pragma once

// The viewport (docs/architecture/editor.md#viewport, #1022): the scene drawn in a part of the window through
// the editor's own camera (the App's GameView, #1020), panned with the middle or right mouse button, zoomed
// with the wheel around the mouse, with a grid. The camera of the view is a ViewCamera, which needs no ImGui.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/editor/panel.hpp>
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

private:
    void drawGrid(Vec2 origin, Vec2 size, const Theme& theme) const;

    ViewCamera m_camera{};
    bool m_showGrid = true;
};

} // namespace teserra::editor
