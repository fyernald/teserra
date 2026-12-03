#include <teserra/scene/flow_field_debug.hpp>

#include <algorithm>
#include <limits>

namespace teserra::scene {

void drawFlowField(renderer::DebugDrawList& draw, const FlowField& field, const FlowFieldDebugStyle& style) {
    constexpr f32 kEverywhere = std::numeric_limits<f32>::max();
    drawFlowField(draw, field, Vec2{-kEverywhere}, Vec2{kEverywhere}, style);
}

void drawFlowField(renderer::DebugDrawList& draw, const FlowField& field, Vec2 min, Vec2 max,
                   const FlowFieldDebugStyle& style) {
    if (!draw.isEnabled() || field.empty()) {
        return;
    }
    const NavGrid& grid = field.grid();
    const IVec2 limit{static_cast<i32>(grid.width()) - 1, static_cast<i32>(grid.height()) - 1};
    // Clamped before the conversion: the whole grid is asked for with bounds no cell index holds.
    const Vec2 size = Vec2{static_cast<f32>(grid.width()), static_cast<f32>(grid.height())} * grid.cellSize();
    const auto cellAt = [&](Vec2 world) {
        const IVec2 cell = grid.cellAt({std::clamp(world.x, grid.origin().x, grid.origin().x + size.x),
                                        std::clamp(world.y, grid.origin().y, grid.origin().y + size.y)});
        return IVec2{std::clamp(cell.x, 0, limit.x), std::clamp(cell.y, 0, limit.y)};
    };
    const IVec2 first = cellAt(min);
    const IVec2 last = cellAt(max);

    u32 farthest = 1;
    for (i32 y = first.y; y <= last.y; ++y) {
        for (i32 x = first.x; x <= last.x; ++x) {
            if (const u32 cost = field.cost({x, y}); cost != FlowField::kUnreachable) {
                farthest = std::max(farthest, cost);
            }
        }
    }
    const f32 cellSize = grid.cellSize();
    for (i32 y = first.y; y <= last.y; ++y) {
        for (i32 x = first.x; x <= last.x; ++x) {
            const Vec2 center = grid.centerOf({x, y});
            if (grid.blocked({x, y})) {
                draw.rect({.position = center - Vec2{cellSize * 0.4F}, .size = Vec2{cellSize * 0.8F}},
                          style.blocked, style.z);
                continue;
            }
            const u32 cost = field.cost({x, y});
            if (cost == FlowField::kUnreachable) {
                continue;
            }
            const f32 part = static_cast<f32>(cost) / static_cast<f32>(farthest);
            const Color color = math::lerp(style.near, style.far, part);
            const Vec2 way = field.direction({x, y});
            if (way == Vec2{}) {
                draw.cross({center, style.z}, cellSize * 0.5F, color);
                continue;
            }
            const Vec2 tip = center + (way * (cellSize * 0.35F));
            const Vec2 back = tip - (way * (cellSize * 0.2F));
            const Vec2 side = Vec2{-way.y, way.x} * (cellSize * 0.12F);
            draw.line({center - (way * (cellSize * 0.35F)), style.z}, {tip, style.z}, color);
            draw.line({tip, style.z}, {back + side, style.z}, color);
            draw.line({tip, style.z}, {back - side, style.z}, color);
        }
    }
}

} // namespace teserra::scene
