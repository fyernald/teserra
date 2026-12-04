#include <teserra/scene/crowd_debug.hpp>

#include <algorithm>

namespace teserra::scene {

void drawCrowdDensity(renderer::DebugDrawList& draw, const CrowdGrid& crowd, const CrowdDebugStyle& style) {
    if (!draw.isEnabled()) {
        return;
    }
    const f32 size = crowd.cellSize();
    const f32 full = static_cast<f32>(std::max(style.crowded, 2U) - 1);
    for (i32 y = 0; y < static_cast<i32>(crowd.height()); ++y) {
        for (i32 x = 0; x < static_cast<i32>(crowd.width()); ++x) {
            const u32 bodies = crowd.count({x, y});
            if (bodies == 0) {
                continue;
            }
            const f32 part = std::min(static_cast<f32>(bodies - 1) / full, 1.0F);
            const Vec2 corner =
                crowd.origin() + (Vec2{static_cast<f32>(x), static_cast<f32>(y)} * size) + (size * 0.05F);
            draw.rect({.position = corner, .size = Vec2{size * 0.9F}},
                      math::lerp(style.sparse, style.dense, part), style.z);
        }
    }
}

} // namespace teserra::scene
