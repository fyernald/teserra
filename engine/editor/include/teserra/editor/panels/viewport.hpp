#pragma once

// The viewport (docs/architecture/editor.md#viewport, #1022): the scene drawn in a part of the window through
// the editor's own camera (the App's GameView with the edited scene, #1020), panned with the middle or right
// mouse button, zoomed with the wheel around the mouse, with a grid, and the outlines of colliders and of
// what cameras see (#1030). Clicks and boxes select; the handles of the move, rotate and scale tools change
// the selection, snapping to steps or to the art's pixels. The grid, the selection and the handles are debug
// lines of the edited scene, so they move with it. The math is in ViewCamera and view_tools.hpp, which need
// no window.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/view_tools.hpp>
#include <teserra/editor/viewport_tool.hpp>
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
    /// Looks at the middle of `box` from far enough that all of it shows in a view of `viewSize` pixels, with
    /// a margin of `margin` times its size around it; a box of no size keeps the height.
    void frame(const Aabb& box, Vec2 viewSize, f32 margin = 1.25F) noexcept;
    /// The view as the App's tool view: an orthographic camera at the center.
    [[nodiscard]] scene::ToolView toolView() const;
    /// The same camera with its center moved to the nearest whole pixel of a view of `viewSize` pixels, so
    /// that pixel art drawn through it does not shimmer as the view pans. A view of no size keeps the center.
    [[nodiscard]] ViewCamera onWholePixels(Vec2 viewSize) const noexcept;
};

/// How the viewport's camera moves: a resource of the editor's window, which the viewport reads every frame
/// and the Camera tab edits (docs/architecture/editor.md#camera). They are the editor's, not the scene's, so
/// they are not in the scene's history.
struct ViewSettings {
    /// How fast a drag pans the view: 1 keeps the world under the mouse, 2 moves it twice as far.
    f32 panSpeed = 1.0F;
    /// How much a notch of the wheel zooms: the shown height is multiplied by 0.85 to this power.
    f32 zoomSpeed = 1.0F;
    /// Whether the view's center stays on whole pixels of the view (ViewCamera::onWholePixels()).
    bool wholePixels = false;

    /// The slowest and fastest speeds the Camera tab offers.
    static constexpr f32 kMinSpeed = 0.1F;
    /// The fastest speed the Camera tab offers.
    static constexpr f32 kMaxSpeed = 10.0F;
};

/// The step of the grid for a view that shows `height` world units in `pixels` pixels: a power of ten, or two
/// or five of one, so the lines are at least `minPixels` apart.
[[nodiscard]] f32 gridStep(f32 height, f32 pixels, f32 minPixels = 12.0F) noexcept;

/// The viewport panel.
class ViewportPanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Viewport"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Center; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The editor's camera.
    [[nodiscard]] ViewCamera& camera() noexcept { return m_camera; }
    /// Whether the grid is drawn.
    [[nodiscard]] bool& showGrid() noexcept { return m_showGrid; }
    /// Whether the view shows the scene with its lights and darkness, as the game does, or every sprite in
    /// its own colors (Lit in the bar); the scene's lights stay as they are either way.
    [[nodiscard]] bool& lit() noexcept { return m_lit; }
    /// The view the App draws the scene through: the editor's camera, lit or not, on whole pixels when the
    /// window's ViewSettings say so.
    [[nodiscard]] scene::ToolView litView() const;
    /// Whether the corner of the view shows what the last frame drew: the frame rate, the entities, the draw
    /// calls, sprites and lights, and the memory the editor uses.
    [[nodiscard]] bool& showStats() noexcept { return m_showStats; }
    /// Whether the view draws the outlines of colliders: the boxes of Collider and the shapes of Collider2D.
    [[nodiscard]] bool& showColliders() noexcept { return m_showColliders; }
    /// Whether the view draws what each orthographic camera of the scene sees, and the rectangle of its
    /// CameraLimits.
    [[nodiscard]] bool& showCameras() noexcept { return m_showCameras; }
    /// The width / height of what a camera of the game sees, for the camera outlines: the App's fixed scene
    /// resolution, else 16:9.
    [[nodiscard]] f32 gameAspect() const noexcept { return m_gameAspect; }
    /// The text of those numbers in the corner of the view.
    [[nodiscard]] ecs::Entity statsText() const noexcept { return m_statsText; }
    /// Moves the camera so that the selection fills the view, or every entity when nothing is selected
    /// (framedBounds()); nothing when the scene is empty.
    void frameSelection(Document& document);
    /// The tool that drags in the view.
    [[nodiscard]] ViewTool tool() const noexcept { return m_tool; }
    /// Changes the tool; a drag underway goes on with the old one.
    void setTool(ViewTool tool) noexcept { m_tool = tool; }
    /// What drags snap to.
    [[nodiscard]] Snapping& snapping() noexcept { return m_snapping; }
    /// The rect that shows the scene: the picture of the App's game view, and what the mouse uses.
    [[nodiscard]] ecs::Entity view() const noexcept { return m_view; }
    /// The frame around the view while the game plays or is paused; hidden otherwise.
    [[nodiscard]] ecs::Entity playingFrame() const noexcept { return m_playingFrame; }
    /// The bar over the view that says the game plays or is paused, and that changes go when it stops.
    [[nodiscard]] ecs::Entity playingBar() const noexcept { return m_playingBar; }
    /// The words over the view while another view of the window draws the scene (SceneViews).
    [[nodiscard]] ecs::Entity elsewhereText() const noexcept { return m_elsewhere; }
    /// The text under the view that shows where the mouse is in the world.
    [[nodiscard]] ecs::Entity pointerText() const noexcept { return m_where; }
    /// Where the view is in the window last frame, in window coordinates (those of the mouse).
    [[nodiscard]] Rect viewRect() const noexcept { return m_viewRect; }

private:
    void buildBar(EditorContext& context, ecs::Entity root);
    void updateBar(EditorContext& context);
    // The bar and the frame that say the game plays, while it does.
    void showPlaying(EditorContext& context);
    // Shows the numbers of the last frame in the corner of the view, while they are on.
    void showStats(EditorContext& context);
    // The mouse in the view: the wheel zooms, the middle or right button drags the view, the left one selects
    // and drags the tool's handles, or goes to the ActiveViewportTool that wants it.
    void handleMouse(EditorContext& context);
    // The tool of the window's ActiveViewportTool, when it wants the left button now; nullptr otherwise.
    [[nodiscard]] ViewportTool* activeTool(EditorContext& context) const;
    // The grid, the selection and the tool's handles, as debug lines of the edited scene.
    void drawOverlay(EditorContext& context, ToolHandle hovered) const;
    // The outlines of colliders and of what cameras see, while they are on.
    void drawShapes(EditorContext& context) const;
    // A picture or a prefab dragged from the assets and dropped on the view: placed where it was dropped.
    void placeDropped(EditorContext& context);

    ViewCamera m_camera{};
    bool m_showGrid = true;
    bool m_showStats = true;
    bool m_showColliders = false;
    bool m_showCameras = true;
    bool m_lit = true;
    f32 m_gameAspect = 16.0F / 9.0F;
    u64 m_memoryBytes = 0; // the editor's memory, read a few times a second
    u32 m_memoryAge = 0;   // frames since it was read, of the frames between two reads
    ViewTool m_tool = ViewTool::Move;
    Snapping m_snapping{};
    bool m_wholePixels = false; // ViewSettings::wholePixels, read every frame
    HandleSizes m_handles{};
    TransformDrag m_drag;
    ViewPointer m_toolPointer{}; // what the active viewport tool was given this frame
    bool m_toolPressed = false;  // the left button went down over the view for the active viewport tool
    bool m_toolShown = false;    // whether a viewport tool had the mouse this frame
    ecs::Entity m_view{};
    ecs::Entity m_playingBar{}; // over the view while the game plays, with its words
    ecs::Entity m_playingText{};
    ecs::Entity m_playingFrame{}; // around the view while the game plays
    ecs::Entity m_snap{};
    ecs::Entity m_pixels{};
    ecs::Entity m_step{};
    ecs::Entity m_stepPlace{}; // the step with its icon, hidden while drags snap to pixels
    ecs::Entity m_angle{};
    ecs::Entity m_scale{};
    ecs::Entity m_grid{};
    ecs::Entity m_statsCheck{};
    ecs::Entity m_litCheck{};
    ecs::Entity m_collidersCheck{};
    ecs::Entity m_camerasCheck{};
    ecs::Entity m_stats{};
    ecs::Entity m_statsText{};
    ecs::Entity m_zoom{};
    ecs::Entity m_where{};
    ecs::Entity m_elsewhere{}; // the words over the view while another view draws the scene
    Rect m_viewRect{};
    Vec2 m_lastMouse{0.0F};
    bool m_pressed = false; // the left button went down on the view, outside a handle
    bool m_panning = false; // the middle or right button went down on the view
    bool m_boxing = false;  // the left button drags a box of selection
    Vec2 m_pressedAt{0.0F};
    ToolHandle m_hovered = ToolHandle::None;
    ecs::EventCursor m_toggleCursor;
    ecs::EventCursor m_valueCursor;
    ecs::EventCursor m_dropCursor;
};

class EditorWindow;

/// Adds the actions of `viewport`'s tools to `window` (the select, move, rotate and scale tools on Q, W, E
/// and R, snapping, the grid, and framing the selection on F) and puts them on its main toolbar. Both must
/// outlive the actions.
void addViewportActions(EditorWindow& window, ViewportPanel& viewport);

} // namespace teserra::editor
