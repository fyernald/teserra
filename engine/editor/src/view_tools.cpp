#include <teserra/editor/view_tools.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/panels/outliner.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene_file.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>

namespace teserra::editor {

namespace {

constexpr f32 kDegrees = std::numbers::pi_v<f32> / 180.0F;

Vec2 rotated(Vec2 v, f32 radians) noexcept {
    const f32 c = std::cos(radians);
    const f32 s = std::sin(radians);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

// The distance from `point` to the segment from `a` to `b`.
f32 distanceToSegment(Vec2 point, Vec2 a, Vec2 b) noexcept {
    const Vec2 ab = b - a;
    const f32 length = math::dot(ab, ab);
    const f32 t = length > 0.0F ? std::clamp(math::dot(point - a, ab) / length, 0.0F, 1.0F) : 0.0F;
    return math::length(point - (a + ab * t));
}

bool insideSquare(Vec2 point, Vec2 middle, f32 half) noexcept {
    return std::abs(point.x - middle.x) <= half && std::abs(point.y - middle.y) <= half;
}

// The matrix from the world to the space of `entity`'s parent: the identity at the top of the scene.
Mat4 parentInverse(Document& document, ecs::Entity entity) {
    ecs::World& world = document.world();
    if (const scene::Parent* parent = world.tryGet<scene::Parent>(entity);
        parent != nullptr && world.isAlive(parent->entity)) {
        if (const scene::GlobalTransform* global = world.tryGet<scene::GlobalTransform>(parent->entity)) {
            return math::inverse(global->matrix);
        }
    }
    return Mat4{1.0F};
}

// A world offset in the space whose inverse matrix is `inverse`: the translation of the matrix does not
// count.
Vec2 toLocal(const Mat4& inverse, Vec2 offset) noexcept {
    const Vec4 local = inverse * Vec4{offset.x, offset.y, 0.0F, 0.0F};
    return {local.x, local.y};
}

bool contains2D(const Aabb& box, Vec2 point) noexcept {
    return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y && point.y <= box.max.y;
}

} // namespace

f32 snapTo(f32 value, f32 step) noexcept {
    return step > 0.0F ? std::round(value / step) * step : value;
}

f32 pixelSize(Document& document) {
    const scene::PixelSnap* snap = document.world().tryResource<scene::PixelSnap>();
    const f32 perUnit =
        snap != nullptr && snap->pixelsPerUnit > 0.0F ? snap->pixelsPerUnit : renderer::kDefaultPixelsPerUnit;
    return 1.0F / perUnit;
}

f32 positionStep(Document& document, const Snapping& snapping) {
    return snapping.pixels ? pixelSize(document) : snapping.step;
}

Vec2 worldPosition(Document& document, ecs::Entity entity) {
    ecs::World& world = document.world();
    if (const scene::GlobalTransform* global = world.tryGet<scene::GlobalTransform>(entity)) {
        const Vec3 at = global->translation();
        return {at.x, at.y};
    }
    if (const scene::Transform* local = world.tryGet<scene::Transform>(entity)) {
        return local->position2D();
    }
    return Vec2{0.0F};
}

Aabb entityBounds(Document& document, ecs::Entity entity, f32 markerSize) {
    ecs::World& world = document.world();
    const scene::SpriteRenderer* sprite = world.tryGet<scene::SpriteRenderer>(entity);
    const scene::GlobalTransform* global = world.tryGet<scene::GlobalTransform>(entity);
    if (sprite != nullptr && global != nullptr) {
        return scene::spriteBounds(*sprite, global->matrix);
    }
    const Vec2 at = worldPosition(document, entity);
    const f32 half = markerSize * 0.5F;
    return Aabb{.min = {at.x - half, at.y - half, 0.0F}, .max = {at.x + half, at.y + half, 0.0F}};
}

std::optional<Aabb> framedBounds(Document& document, f32 markerSize) {
    std::optional<Aabb> framed;
    const auto add = [&](ecs::Entity entity) {
        if (!document.world().has<scene::Transform>(entity)) {
            return;
        }
        const Aabb box = entityBounds(document, entity, markerSize);
        if (!framed) {
            framed = box;
            return;
        }
        for (int axis = 0; axis < 3; ++axis) {
            framed->min[axis] = std::min(framed->min[axis], box.min[axis]);
            framed->max[axis] = std::max(framed->max[axis], box.max[axis]);
        }
    };
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    if (!selected.empty()) {
        std::ranges::for_each(selected, add);
    } else {
        for (const OutlinerRow& row : outlinerRows(document)) {
            add(row.entity);
        }
    }
    return framed;
}

std::optional<ecs::Entity> pickEntity(Document& document, Vec2 world, f32 markerSize) {
    ecs::World& entities = document.world();
    std::optional<ecs::Entity> best;
    // Higher layer, then higher sort depth, then smaller area.
    std::tuple<i64, f32, f32> bestRank{};
    entities.forEachEntity([&](ecs::Entity entity) {
        if (document.idOf(entity) == 0 || !entities.has<scene::Transform>(entity)) {
            return;
        }
        const Aabb box = entityBounds(document, entity, markerSize);
        if (!contains2D(box, world)) {
            return;
        }
        const scene::SpriteRenderer* sprite = entities.tryGet<scene::SpriteRenderer>(entity);
        const f32 area = (box.max.x - box.min.x) * (box.max.y - box.min.y);
        const std::tuple<i64, f32, f32> rank{sprite != nullptr ? static_cast<i64>(sprite->layer) : -1,
                                             sprite != nullptr ? sprite->sortDepth : 0.0F, -area};
        if (!best || rank > bestRank) {
            best = entity;
            bestRank = rank;
        }
    });
    return best;
}

std::vector<ecs::Entity> entitiesInBox(Document& document, Vec2 a, Vec2 b) {
    const Vec2 low{std::min(a.x, b.x), std::min(a.y, b.y)};
    const Vec2 high{std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<ecs::Entity> inside;
    for (const OutlinerRow& row : outlinerRows(document)) {
        const Vec2 at = worldPosition(document, row.entity);
        if (document.world().has<scene::Transform>(row.entity) && at.x >= low.x && at.x <= high.x &&
            at.y >= low.y && at.y <= high.y) {
            inside.push_back(row.entity);
        }
    }
    return inside;
}

Vec2 selectionCenter(Document& document) {
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    if (selected.empty()) {
        return Vec2{0.0F};
    }
    Vec2 sum{0.0F};
    for (const ecs::Entity entity : selected) {
        sum += worldPosition(document, entity);
    }
    return sum / static_cast<f32>(selected.size());
}

ToolHandle handleAt(ViewTool tool, Vec2 center, Vec2 mouse, const HandleSizes& sizes) noexcept {
    // In pixels of the view, y down: the x arm points right, the y arm up.
    const Vec2 xEnd = center + Vec2{sizes.length, 0.0F};
    const Vec2 yEnd = center - Vec2{0.0F, sizes.length};
    switch (tool) {
        case ViewTool::Select:
            return ToolHandle::None;
        case ViewTool::Move:
        case ViewTool::Scale: {
            const bool move = tool == ViewTool::Move;
            if (insideSquare(mouse, center, sizes.square)) {
                return move ? ToolHandle::MoveXY : ToolHandle::ScaleXY;
            }
            if (distanceToSegment(mouse, center, xEnd) <= sizes.reach) {
                return move ? ToolHandle::MoveX : ToolHandle::ScaleX;
            }
            if (distanceToSegment(mouse, center, yEnd) <= sizes.reach) {
                return move ? ToolHandle::MoveY : ToolHandle::ScaleY;
            }
            return ToolHandle::None;
        }
        case ViewTool::Rotate:
            return std::abs(math::length(mouse - center) - sizes.length) <= sizes.reach ? ToolHandle::Rotate
                                                                                        : ToolHandle::None;
    }
    return ToolHandle::None;
}

void TransformDrag::begin(Document& document, ToolHandle handle, Vec2 world) {
    m_starts.clear();
    for (const ecs::Entity entity : document.selectedEntities()) {
        if (const scene::Transform* local = document.world().tryGet<scene::Transform>(entity)) {
            m_starts.push_back(Start{.entity = entity,
                                     .local = *local,
                                     .world = worldPosition(document, entity),
                                     .parentInverse = parentInverse(document, entity)});
        }
    }
    m_handle = m_starts.empty() ? ToolHandle::None : handle;
    m_from = world;
    m_center = selectionCenter(document);
    ++m_drags;
}

void TransformDrag::update(Document& document, Vec2 world, const Snapping& snapping) {
    if (!active()) {
        return;
    }
    const bool moving =
        m_handle == ToolHandle::MoveX || m_handle == ToolHandle::MoveY || m_handle == ToolHandle::MoveXY;
    Vec2 delta{0.0F};
    if (moving) {
        delta = world - m_from;
        // The first entity lands on the step, and the others keep their places around it.
        if (const f32 step = snapping.enabled ? positionStep(document, snapping) : 0.0F; step > 0.0F) {
            const Vec2 target = m_starts.front().world + delta;
            delta = Vec2{snapTo(target.x, step), snapTo(target.y, step)} - m_starts.front().world;
        }
        if (m_handle == ToolHandle::MoveX) {
            delta.y = 0.0F;
        } else if (m_handle == ToolHandle::MoveY) {
            delta.x = 0.0F;
        }
    }
    f32 angle = 0.0F;
    if (m_handle == ToolHandle::Rotate) {
        const Vec2 from = m_from - m_center;
        const Vec2 to = world - m_center;
        angle = std::atan2(to.y, to.x) - std::atan2(from.y, from.x);
        if (snapping.enabled) {
            angle = snapTo(angle / kDegrees, snapping.angle) * kDegrees;
        }
    }
    Vec2 factor{1.0F};
    if (m_handle == ToolHandle::ScaleX || m_handle == ToolHandle::ScaleY || m_handle == ToolHandle::ScaleXY) {
        const Vec2 from = m_from - m_center;
        const Vec2 to = world - m_center;
        const auto ratio = [](f32 now, f32 before) { return std::abs(before) > 1e-4F ? now / before : 1.0F; };
        if (m_handle == ToolHandle::ScaleX) {
            factor.x = ratio(to.x, from.x);
        } else if (m_handle == ToolHandle::ScaleY) {
            factor.y = ratio(to.y, from.y);
        } else {
            factor = Vec2{ratio(math::length(to), math::length(from))};
        }
        if (snapping.enabled) {
            factor = Vec2{snapTo(factor.x, snapping.scale), snapTo(factor.y, snapping.scale)};
        }
    }

    std::vector<ecs::Entity> touched;
    touched.reserve(m_starts.size());
    for (const Start& start : m_starts) {
        touched.push_back(start.entity);
    }
    const auto edit = [&](ecs::World& entities) -> Result<void> {
        for (const Start& start : m_starts) {
            scene::Transform* transform = entities.tryGet<scene::Transform>(start.entity);
            if (transform == nullptr) {
                continue;
            }
            *transform = start.local;
            // Where its position goes in the world, around the middle of the selection for a turn or a scale.
            const Vec2 fromCenter = start.world - m_center;
            const Vec2 moved = m_center + rotated(fromCenter * factor, angle) + delta;
            const Vec2 offset = toLocal(start.parentInverse, moved - start.world);
            transform->setPosition2D(start.local.position2D() + offset);
            if (angle != 0.0F) {
                transform->setRotation2D(start.local.rotation2D() + angle);
            }
            transform->scale.x = start.local.scale.x * factor.x;
            transform->scale.y = start.local.scale.y * factor.y;
        }
        return {};
    };
    const char* label = moving ? "Move" : m_handle == ToolHandle::Rotate ? "Rotate" : "Scale";
    static_cast<void>(document.change(label, touched, edit, ChangeOptions{.mergeKey = (m_drags << 1U) | 1U}));
}

void TransformDrag::end(Document& document) {
    m_handle = ToolHandle::None;
    m_starts.clear();
    document.closeGesture();
}

} // namespace teserra::editor
