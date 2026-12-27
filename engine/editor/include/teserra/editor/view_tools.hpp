#pragma once

// The tools of the viewport (docs/architecture/editor.md#viewport, #1022): picking an entity under the mouse
// or in a box, the handles of moving, rotating and scaling, and dragging them with snapping to steps or to
// the art's pixels. All of it is math on the document's scene and on pixels of the view, without UI, so
// the viewport only draws it and passes the mouse on.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/scene/transform.hpp>

#include <optional>
#include <vector>

namespace teserra::editor {

class Document;

/// What a drag in the viewport does.
enum class ViewTool : u8 {
    /// Clicks select, drags draw a box that selects.
    Select,
    /// The handles move the selection.
    Move,
    /// The handle turns the selection.
    Rotate,
    /// The handles scale the selection.
    Scale,
};

/// The steps a drag snaps to while snapping is on.
struct Snapping {
    /// Whether drags snap.
    bool enabled = false;
    /// Whether positions snap to the art's pixels (1 / PixelSnap::pixelsPerUnit) instead of `step`.
    bool pixels = true;
    /// The step of positions, in world units, when not snapping to pixels.
    f32 step = 0.5F;
    /// The step of rotations, in degrees.
    f32 angle = 15.0F;
    /// The step of scales.
    f32 scale = 0.1F;
};

/// `value` rounded to the nearest whole multiple of `step`; `value` itself for a step of 0 or less.
[[nodiscard]] f32 snapTo(f32 value, f32 step) noexcept;

/// The size of one of the art's pixels in world units: 1 / the PixelSnap resource's pixels per unit, or of
/// the default 16 pixels per unit without one.
[[nodiscard]] f32 pixelSize(Document& document);

/// The step positions snap to: a pixel, or Snapping::step.
[[nodiscard]] f32 positionStep(Document& document, const Snapping& snapping);

/// Where `entity` is in the world: the translation of its GlobalTransform, or its Transform's position
/// without one.
[[nodiscard]] Vec2 worldPosition(Document& document, ecs::Entity entity);

/// The world box `entity` covers: its sprite's quad (scene::spriteBounds()) or, without a sprite, a square of
/// `markerSize` world units around its position.
[[nodiscard]] Aabb entityBounds(Document& document, ecs::Entity entity, f32 markerSize);

/// The entity of the scene under the world point `world`: of those whose bounds hold it, the one drawn on top
/// (the highest SpriteRenderer layer, then sort depth), then the smallest. Entities without a sprite count
/// within `markerSize` / 2 of their position. Only entities with a stable id and a Transform are picked.
[[nodiscard]] std::optional<ecs::Entity> pickEntity(Document& document, Vec2 world, f32 markerSize);

/// The entities whose position is inside the world box between `a` and `b` (any two corners), in the order of
/// the outliner's top entities and then their children.
[[nodiscard]] std::vector<ecs::Entity> entitiesInBox(Document& document, Vec2 a, Vec2 b);

/// The world box that holds the bounds of the selected entities (entityBounds()), or of every entity with a
/// stable id and a Transform when nothing is selected; nullopt when there are none.
[[nodiscard]] std::optional<Aabb> framedBounds(Document& document, f32 markerSize);

/// The middle of the selected entities' positions; the origin when nothing is selected.
[[nodiscard]] Vec2 selectionCenter(Document& document);

/// A handle of the tool at the selection.
enum class ToolHandle : u8 {
    None,
    /// Moves along x only.
    MoveX,
    /// Moves along y only.
    MoveY,
    /// Moves freely: the square at the middle.
    MoveXY,
    /// Turns: the ring.
    Rotate,
    /// Scales along x only.
    ScaleX,
    /// Scales along y only.
    ScaleY,
    /// Scales both axes alike: the square at the middle.
    ScaleXY,
};

/// The sizes of the handles in pixels of the view.
struct HandleSizes {
    /// The length of the arms of the move and scale handles, and the radius of the rotate ring.
    f32 length = 80.0F;
    /// How far from a handle the mouse still takes it.
    f32 reach = 6.0F;
    /// Half the side of the square at the middle.
    f32 square = 9.0F;
};

/// The handle of `tool` under `mouse`, for handles drawn at `center` (both in pixels of the view, y down);
/// ToolHandle::None if none is, or for the Select tool.
[[nodiscard]] ToolHandle handleAt(ViewTool tool, Vec2 center, Vec2 mouse,
                                  const HandleSizes& sizes = {}) noexcept;

/// A drag of a handle: from the press to the release, every move is one merged edit of the document, computed
/// from where the selection was when the drag began, so snapping and the order of moves add no error.
class TransformDrag {
public:
    /// Starts dragging `handle` with the mouse at the world point `world`. The selection's Transforms are
    /// remembered.
    void begin(Document& document, ToolHandle handle, Vec2 world);
    /// The mouse is at the world point `world`: sets the selection's Transforms as the handle moves them from
    /// where they were, with `snapping`. Nothing outside a drag.
    void update(Document& document, Vec2 world, const Snapping& snapping);
    /// The mouse was let go: the edit is one step of the history from now on.
    void end(Document& document);
    /// Whether a drag is underway.
    [[nodiscard]] bool active() const noexcept { return m_handle != ToolHandle::None; }
    /// The handle being dragged.
    [[nodiscard]] ToolHandle handle() const noexcept { return m_handle; }

private:
    struct Start {
        ecs::Entity entity{};
        scene::Transform local{};
        Vec2 world{0.0F};
        Mat4 parentInverse{1.0F}; // world to the parent's space
    };

    ToolHandle m_handle = ToolHandle::None;
    Vec2 m_from{0.0F};
    Vec2 m_center{0.0F};
    std::vector<Start> m_starts;
    u64 m_drags = 0; // every drag is a gesture of its own
};

} // namespace teserra::editor
