#include <teserra/scene/ui.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/commands.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace teserra::scene {

namespace {

// The nearest ancestor of `entity` with a UiRect, or a null entity; counts the UI ancestors into `depth`.
ecs::Entity uiAncestors(ecs::SystemContext& context, ecs::Entity entity, u32& depth) {
    ecs::Entity nearest{};
    depth = 0;
    ecs::Entity current = entity;
    for (u32 level = 0; level < kMaxHierarchyDepth; ++level) {
        const Parent* parent = context.tryGet<const Parent>(current);
        if (parent == nullptr || !context.isAlive(parent->entity)) {
            return nearest;
        }
        current = parent->entity;
        if (context.has<UiRect>(current)) {
            if (nearest.isNull()) {
                nearest = current;
            }
            ++depth;
        }
    }
    return nearest; // a cycle: the transform system asserts it
}

Rect intersection(const Rect& a, const Rect& b) noexcept {
    const Vec2 min{std::max(a.position.x, b.position.x), std::max(a.position.y, b.position.y)};
    const Vec2 max{std::min(a.position.x + a.size.x, b.position.x + b.size.x),
                   std::min(a.position.y + a.size.y, b.position.y + b.size.y)};
    return {.position = min, .size = {std::max(max.x - min.x, 0.0F), std::max(max.y - min.y, 0.0F)}};
}

// The bounds of `rect` after `visual`.
Rect transformedBounds(const Mat4& visual, const Rect& rect) noexcept {
    Vec2 min{std::numeric_limits<f32>::max()};
    Vec2 max{std::numeric_limits<f32>::lowest()};
    for (const Vec2 corner : {rect.position, rect.position + Vec2{rect.size.x, 0.0F},
                              rect.position + Vec2{0.0F, rect.size.y}, rect.position + rect.size}) {
        const Vec2 point = Vec2{visual * Vec4{corner, 0.0F, 1.0F}};
        min = {std::min(min.x, point.x), std::min(min.y, point.y)};
        max = {std::max(max.x, point.x), std::max(max.y, point.y)};
    }
    return {.position = min, .size = max - min};
}

// Where a position of `align` puts something of `size` in `room` along one axis (0 is the low end): its
// offset.
f32 alignedOffset(UiAlign align, f32 room, f32 size) noexcept {
    switch (align) {
        case UiAlign::Center:
            return (room - size) * 0.5F;
        case UiAlign::End:
            return room - size;
        case UiAlign::Start:
        case UiAlign::Stretch:
            return 0.0F;
    }
    return 0.0F;
}

// `size` kept between a child's `min` and `max` (0: no limit); the minimum wins over the maximum.
f32 limitedSize(f32 size, f32 min, f32 max) noexcept {
    if (max > 0.0F) {
        size = std::min(size, max);
    }
    return std::max(size, min);
}

// The visible UI children of a container in `scratch.items`, with the size each wants inside its limits.
void gatherItems(ecs::SystemContext& context, const Children& children, UiLayoutScratch& scratch) {
    scratch.items.clear();
    for (const ecs::Entity child : children.entities) {
        const UiRect* rect = context.isAlive(child) ? context.tryGet<const UiRect>(child) : nullptr;
        if (rect == nullptr || !rect->visible) {
            continue; // a hidden child takes no room
        }
        UiLayoutScratch::Item item;
        item.entity = child;
        if (const UiLayoutItem* layoutItem = context.tryGet<const UiLayoutItem>(child)) {
            item.grow = std::max(layoutItem->grow, 0.0F);
            item.minSize = {std::max(layoutItem->minSize.x, 0.0F), std::max(layoutItem->minSize.y, 0.0F)};
            item.maxSize = {std::max(layoutItem->maxSize.x, 0.0F), std::max(layoutItem->maxSize.y, 0.0F)};
        }
        item.want = {limitedSize(std::max(rect->size.x, 0.0F), item.minSize.x, item.maxSize.x),
                     limitedSize(std::max(rect->size.y, 0.0F), item.minSize.y, item.maxSize.y)};
        scratch.items.push_back(item);
    }
}

// Records `cell` as the place of `item`'s entity this frame.
void placeItem(UiLayoutScratch& scratch, const UiLayoutScratch::Item& item, const Rect& cell) {
    const u32 slot = static_cast<u32>(scratch.cells.size()) + 1U;
    scratch.cells.push_back(cell);
    if (item.entity.index() >= scratch.cellOf.size()) {
        scratch.cellOf.resize(usize{item.entity.index()} + 1U, 0U);
    }
    scratch.cellOf[item.entity.index()] = slot;
}

// A child's size across the layout direction in `room`: all of it for Stretch, else its own; in its limits.
f32 crossSize(UiAlign cross, f32 room, f32 want, f32 min, f32 max) noexcept {
    return limitedSize(cross == UiAlign::Stretch ? room : std::min(want, room), min, max);
}

// Rows of `columns` cells of equal width, each row as tall as its tallest child.
void layoutGrid(const UiContainer& container, const Rect& inner, UiLayoutScratch& scratch) {
    const u32 columns = std::max(container.columns, 1U);
    const f32 cellWidth =
        std::max(inner.size.x - (container.spacing * static_cast<f32>(columns - 1U)), 0.0F) /
        static_cast<f32>(columns);
    const usize rows = (scratch.items.size() + columns - 1U) / columns;
    scratch.rowHeights.assign(rows, 0.0F);
    for (usize index = 0; index < scratch.items.size(); ++index) {
        scratch.rowHeights[index / columns] =
            std::max(scratch.rowHeights[index / columns], scratch.items[index].want.y);
    }
    f32 top = inner.position.y + inner.size.y;
    for (usize row = 0; row < rows; ++row) {
        for (u32 column = 0; column < columns; ++column) {
            const usize index = (row * columns) + column;
            if (index >= scratch.items.size()) {
                break;
            }
            const UiLayoutScratch::Item& item = scratch.items[index];
            const f32 cellX = inner.position.x + (static_cast<f32>(column) * (cellWidth + container.spacing));
            const f32 width =
                crossSize(container.cross, cellWidth, item.want.x, item.minSize.x, item.maxSize.x);
            const f32 height = crossSize(container.cross, scratch.rowHeights[row], item.want.y,
                                         item.minSize.y, item.maxSize.y);
            placeItem(
                scratch, item,
                {.position = {cellX + alignedOffset(container.cross, cellWidth, width),
                              top - height - alignedOffset(container.cross, scratch.rowHeights[row], height)},
                 .size = {width, height}});
        }
        top -= scratch.rowHeights[row] + container.spacing;
    }
}

// Rows from the left that wrap: a child that does not fit what is left of its row starts the next one. Each
// row is as tall as its tallest child; `main` places a row's children in its width, `cross` a child in its
// row.
void layoutWrap(const UiContainer& container, const Rect& inner, UiLayoutScratch& scratch) {
    // A row is the items from its start to the next row's start: its width with the spacing, its height.
    scratch.rowStarts.clear();
    scratch.rowWidths.clear();
    scratch.rowHeights.clear();
    for (usize index = 0; index < scratch.items.size(); ++index) {
        const Vec2 want = scratch.items[index].want;
        const bool fits = !scratch.rowStarts.empty() &&
                          scratch.rowWidths.back() + container.spacing + want.x <= inner.size.x;
        if (fits) {
            scratch.rowWidths.back() += container.spacing + want.x;
            scratch.rowHeights.back() = std::max(scratch.rowHeights.back(), want.y);
        } else {
            scratch.rowStarts.push_back(index); // a child wider than the row has one of its own
            scratch.rowWidths.push_back(want.x);
            scratch.rowHeights.push_back(want.y);
        }
    }
    f32 top = inner.position.y + inner.size.y;
    for (usize row = 0; row < scratch.rowStarts.size(); ++row) {
        const usize end =
            row + 1 < scratch.rowStarts.size() ? scratch.rowStarts[row + 1] : scratch.items.size();
        const f32 height = scratch.rowHeights[row];
        f32 x = inner.position.x + alignedOffset(container.main, inner.size.x, scratch.rowWidths[row]);
        for (usize index = scratch.rowStarts[row]; index < end; ++index) {
            const UiLayoutScratch::Item& item = scratch.items[index];
            const f32 itemHeight =
                crossSize(container.cross, height, item.want.y, item.minSize.y, item.maxSize.y);
            placeItem(scratch, item,
                      {.position = {x, top - itemHeight - alignedOffset(container.cross, height, itemHeight)},
                       .size = {item.want.x, itemHeight}});
            x += item.want.x + container.spacing;
        }
        top -= height + container.spacing;
    }
}

// Shares `free` room among the growing items in proportion to their `grow`, along one axis, into each
// item's `size`: what a child cannot take past its maximum goes to the others.
void growItems(UiLayoutScratch& scratch, bool horizontal, f32 free) {
    for (usize pass = 0; pass < scratch.items.size() && free > 0.0F; ++pass) {
        f32 growth = 0.0F;
        for (const UiLayoutScratch::Item& item : scratch.items) {
            growth += item.full ? 0.0F : item.grow;
        }
        if (growth <= 0.0F) {
            return;
        }
        f32 given = 0.0F;
        bool filled = false;
        for (UiLayoutScratch::Item& item : scratch.items) {
            if (item.full || item.grow <= 0.0F) {
                continue;
            }
            const f32 max = horizontal ? item.maxSize.x : item.maxSize.y;
            f32 size = item.size + (free * item.grow / growth);
            if (max > 0.0F && size >= max) {
                size = std::max(max, item.size);
                item.full = true;
                filled = true;
            }
            given += size - item.size;
            item.size = size;
        }
        free -= given;
        if (!filled) {
            return; // everyone took their whole share
        }
    }
}

// One row (Horizontal) or column (Vertical): children in order with their own size along it, the free room
// going to the children that grow.
void layoutLine(const UiContainer& container, const Rect& inner, UiLayoutScratch& scratch) {
    const bool horizontal = container.kind == UiLayoutKind::Horizontal;
    const f32 mainRoom = horizontal ? inner.size.x : inner.size.y;
    const f32 crossRoom = horizontal ? inner.size.y : inner.size.x;
    f32 wanted = container.spacing * static_cast<f32>(scratch.items.size() - 1U);
    bool grows = false;
    for (UiLayoutScratch::Item& item : scratch.items) {
        item.size = horizontal ? item.want.x : item.want.y;
        item.full = false;
        wanted += item.size;
        grows = grows || item.grow > 0.0F;
    }
    if (grows) {
        growItems(scratch, horizontal, mainRoom - wanted);
    }
    f32 offset = grows ? 0.0F : alignedOffset(container.main, mainRoom, wanted);
    for (const UiLayoutScratch::Item& item : scratch.items) {
        const f32 mainSize = item.size;
        const f32 across =
            horizontal ? crossSize(container.cross, crossRoom, item.want.y, item.minSize.y, item.maxSize.y)
                       : crossSize(container.cross, crossRoom, item.want.x, item.minSize.x, item.maxSize.x);
        const f32 crossOffset = alignedOffset(container.cross, crossRoom, across);
        Rect cell;
        if (horizontal) {
            cell = {.position = {inner.position.x + offset, inner.position.y + crossOffset},
                    .size = {mainSize, across}};
        } else {
            cell = {.position = {inner.position.x + crossOffset,
                                 inner.position.y + inner.size.y - offset - mainSize},
                    .size = {across, mainSize}};
        }
        placeItem(scratch, item, cell);
        offset += mainSize + container.spacing;
    }
}

// The places a container gives its UI children, in `scratch.cells`, found through `scratch.cellOf` by entity
// index. `inner` is the container's rect inside its padding, y up: the first child of a vertical container is
// at the top.
void layoutContainer(ecs::SystemContext& context, const UiContainer& container, const Children& children,
                     const Rect& outer, UiLayoutScratch& scratch) {
    const Vec4& pad = container.padding; // left, bottom, right, top
    const Rect inner{
        .position = {outer.position.x + pad.x, outer.position.y + pad.y},
        .size = {std::max(outer.size.x - pad.x - pad.z, 0.0F), std::max(outer.size.y - pad.y - pad.w, 0.0F)}};
    gatherItems(context, children, scratch);
    if (scratch.items.empty()) {
        return;
    }
    switch (container.kind) {
        case UiLayoutKind::Grid:
            layoutGrid(container, inner, scratch);
            return;
        case UiLayoutKind::Wrap:
            layoutWrap(container, inner, scratch);
            return;
        case UiLayoutKind::Vertical:
        case UiLayoutKind::Horizontal:
            layoutLine(container, inner, scratch);
            return;
    }
    TESERRA_UNREACHABLE();
}

UiResolved resolve(const UiRect& rect, const Transform* local, const UiResolved* parent,
                   const UiRect* parentRect, Vec2 screen, const Rect* cell = nullptr) noexcept {
    const Rect area = parent != nullptr ? parent->rect : Rect{.position = Vec2{0.0F}, .size = screen};
    const Vec2 anchorMin = area.position + (area.size * rect.anchorMin);
    const Vec2 anchorMax = area.position + (area.size * rect.anchorMax);
    // A child of a container is placed in the cell the container gave it; its position is a nudge from there.
    const Vec2 size = cell != nullptr ? cell->size : (anchorMax - anchorMin) + rect.size;
    const Vec2 pivot = cell != nullptr ? cell->position + (cell->size * rect.pivot) + rect.position
                                       : anchorMin + ((anchorMax - anchorMin) * rect.pivot) + rect.position;

    UiResolved out;
    out.rect = {.position = pivot - (size * rect.pivot), .size = size};
    out.visual = parent != nullptr ? parent->visual : Mat4{1.0F};
    if (local != nullptr) {
        // Move by the transform, then scale and turn around the pivot.
        const Transform around{.position = {pivot + local->position2D(), 0.0F},
                               .rotation = local->rotation,
                               .scale = local->scale};
        const Transform back{.position = {-pivot, 0.0F}};
        out.visual = out.visual * around.matrix() * back.matrix();
    }
    out.visible = rect.visible && (parent == nullptr || parent->visible);
    constexpr i32 kLow = std::numeric_limits<i16>::min();
    constexpr i32 kHigh = std::numeric_limits<i16>::max();
    out.layer = static_cast<i16>(
        std::clamp(i32{rect.layer} + (parent != nullptr ? i32{parent->layer} : 0), kLow, kHigh));
    out.depth = parent != nullptr ? static_cast<u16>(parent->depth + 1U) : u16{0};
    if (parent != nullptr) {
        out.clip = parent->clip;
        out.clipped = parent->clipped;
        if (parentRect != nullptr && parentRect->clipChildren) {
            const Rect bounds = transformedBounds(parent->visual, parent->rect);
            out.clip = out.clipped ? intersection(out.clip, bounds) : bounds;
            out.clipped = true;
        }
    }
    return out;
}

bool contains(const Rect& rect, Vec2 point) noexcept {
    return point.x >= rect.position.x && point.y >= rect.position.y &&
           point.x < rect.position.x + rect.size.x && point.y < rect.position.y + rect.size.y;
}

// The topmost hit among the (entity, UiResolved, UiRect) of `view`.
template <typename View>
ecs::Entity topmost(View&& view, Vec2 point) {
    ecs::Entity best{};
    i16 bestLayer = 0;
    u16 bestDepth = 0;
    for (const auto& [entity, resolved, rect] : view) {
        if (!resolved.visible || !rect.blocksInput || (resolved.clipped && !contains(resolved.clip, point))) {
            continue;
        }
        const Vec2 local = Vec2{math::inverse(resolved.visual) * Vec4{point, 0.0F, 1.0F}};
        if (!contains(resolved.rect, local)) {
            continue;
        }
        const bool above =
            best.isNull() || resolved.layer > bestLayer ||
            (resolved.layer == bestLayer &&
             (resolved.depth > bestDepth || (resolved.depth == bestDepth && entity.index() > best.index())));
        if (above) {
            best = entity;
            bestLayer = resolved.layer;
            bestDepth = resolved.depth;
        }
    }
    return best;
}

} // namespace

f32 uiScale(const UiSettings& settings, UVec2 outputSize) noexcept {
    if (outputSize.x == 0 || outputSize.y == 0 || !(settings.referenceHeight > 0.0F)) {
        return 0.0F;
    }
    const f32 user = std::clamp(settings.userScale, kMinUiUserScale, kMaxUiUserScale);
    const f32 scale = static_cast<f32>(outputSize.y) / settings.referenceHeight * user;
    return settings.integerScale ? std::max(std::floor(scale), 1.0F) : scale;
}

Vec2 uiScreenSize(const UiSettings& settings, UVec2 outputSize) noexcept {
    const f32 scale = uiScale(settings, outputSize);
    return scale > 0.0F ? Vec2{outputSize} / scale : Vec2{0.0F};
}

Vec2 windowToUi(const UiSettings& settings, const UiScreen& screen, Vec2 window) noexcept {
    const f32 scale = uiScale(settings, screen.outputSize);
    if (scale <= 0.0F || screen.windowSize.x == 0 || screen.windowSize.y == 0) {
        return Vec2{0.0F};
    }
    const Vec2 pixels = window * (Vec2{screen.outputSize} / Vec2{screen.windowSize});
    return Vec2{pixels.x, static_cast<f32>(screen.outputSize.y) - pixels.y} / scale;
}

ecs::Entity uiHitTest(ecs::World& world, Vec2 point) {
    return topmost(world.view<const UiResolved, const UiRect>(), point);
}

void uiPointerSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiPointer& pointer = context.resource<UiPointer>();
    pointer.position = windowToUi(context.resource<const UiSettings>(), screen, screen.mousePosition);
    pointer.hovered = topmost(context.view<const UiResolved, const UiRect>(), pointer.position);
    pointer.overUi = !pointer.hovered.isNull();
}

void uiLayoutSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Vec2 screen =
        uiScreenSize(context.resource<const UiSettings>(), context.resource<const UiScreen>().outputSize);
    UiLayoutScratch& scratch = context.resource<UiLayoutScratch>();
    scratch.order.clear();
    scratch.resolved.clear();
    scratch.cells.clear();
    std::fill(scratch.cellOf.begin(), scratch.cellOf.end(), 0U);
    std::fill(scratch.laidOut.begin(), scratch.laidOut.end(), u8{0});
    u32 highest = 0;
    for (const auto& [entity, rect] : context.view<const UiRect>()) {
        UiLayoutScratch::Node node{.entity = entity};
        node.parent = uiAncestors(context, entity, node.depth);
        scratch.order.push_back(node);
        highest = std::max(highest, entity.index());
    }
    if (scratch.order.empty()) {
        return;
    }
    // Parents before children; entities of a depth keep a fixed order. std::ranges::sort does not allocate.
    std::ranges::sort(scratch.order, [](const UiLayoutScratch::Node& a, const UiLayoutScratch::Node& b) {
        return a.depth != b.depth ? a.depth < b.depth : a.entity.index() < b.entity.index();
    });
    scratch.slots.assign(std::max<usize>(scratch.slots.size(), usize{highest} + 1), 0U);

    for (const UiLayoutScratch::Node& node : scratch.order) {
        const UiResolved* parent = nullptr;
        const UiRect* parentRect = nullptr;
        if (!node.parent.isNull()) {
            const u32 slot = scratch.slots[node.parent.index()];
            if (slot != 0) {
                parent = &scratch.resolved[slot - 1];
                parentRect = context.tryGet<const UiRect>(node.parent);
            }
        }
        const UiRect& rect = *context.tryGet<const UiRect>(node.entity);
        // A child of a container: the container lays out all its children when the first one comes up.
        const Rect* cell = nullptr;
        if (parent != nullptr) {
            const UiContainer* container = context.tryGet<const UiContainer>(node.parent);
            const Children* siblings =
                container != nullptr ? context.tryGet<const Children>(node.parent) : nullptr;
            if (siblings != nullptr) {
                if (node.parent.index() >= scratch.laidOut.size()) {
                    scratch.laidOut.resize(usize{node.parent.index()} + 1U, u8{0});
                }
                if (scratch.laidOut[node.parent.index()] == 0U) {
                    scratch.laidOut[node.parent.index()] = 1U;
                    layoutContainer(context, *container, *siblings, parent->rect, scratch);
                }
                if (node.entity.index() < scratch.cellOf.size() &&
                    scratch.cellOf[node.entity.index()] != 0U) {
                    cell = &scratch.cells[scratch.cellOf[node.entity.index()] - 1U];
                }
            }
        }
        // Computed before push_back, which may move the vector the parent points into.
        const UiResolved result =
            resolve(rect, context.tryGet<const Transform>(node.entity), parent, parentRect, screen, cell);
        scratch.resolved.push_back(result);
        scratch.slots[node.entity.index()] = static_cast<u32>(scratch.resolved.size());
        if (UiResolved* out = context.tryGet<UiResolved>(node.entity)) {
            *out = result;
        } else {
            context.commands().add<UiResolved>(node.entity, result);
        }
    }
}

} // namespace teserra::scene
