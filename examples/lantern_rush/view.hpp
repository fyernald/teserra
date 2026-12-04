#pragma once

// What the camera shows: the view's size in world units and whether something lies outside it. Arrows end
// just past its edge (#482, balance::arrowOutOfView), and the markers at the screen's edge point to what is
// out of it (#471).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <cmath>

namespace lantern {

/// The view's height in world units; its width follows the window's shape.
inline constexpr teserra::f32 kViewHeight = 13.5F;

/// Half the view's width and height for a window `width` by `height` pixels (16:9 while it has no size).
[[nodiscard]] inline teserra::Vec2 viewHalf(teserra::u32 width, teserra::u32 height) noexcept {
    const teserra::f32 aspect =
        height > 0 ? static_cast<teserra::f32>(width) / static_cast<teserra::f32>(height) : 16.0F / 9.0F;
    return {kViewHeight * 0.5F * aspect, kViewHeight * 0.5F};
}

/// Whether `at` lies more than `margin` past the edge of the view `half` wide and high around `center`.
[[nodiscard]] inline bool outOfView(teserra::Vec2 at, teserra::Vec2 center, teserra::Vec2 half,
                                    teserra::f32 margin) noexcept {
    return std::abs(at.x - center.x) > half.x + margin || std::abs(at.y - center.y) > half.y + margin;
}

} // namespace lantern
