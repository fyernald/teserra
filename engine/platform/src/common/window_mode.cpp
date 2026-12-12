#include "common/window_mode.hpp"

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <cstdlib>
#include <tuple>

namespace teserra::platform {

namespace {

// Widened, so rectangles at the far ends of a virtual desktop do not overflow.
[[nodiscard]] i64 overlapArea(const ScreenRect& a, const ScreenRect& b) noexcept {
    const i64 left = std::max<i64>(a.position.x, b.position.x);
    const i64 top = std::max<i64>(a.position.y, b.position.y);
    const i64 right = std::min<i64>(i64{a.position.x} + a.size.x, i64{b.position.x} + b.size.x);
    const i64 bottom = std::min<i64>(i64{a.position.y} + a.size.y, i64{b.position.y} + b.size.y);
    return right > left && bottom > top ? (right - left) * (bottom - top) : 0;
}

// Twice the center, so no division is needed.
[[nodiscard]] i64 centerX2(const ScreenRect& rect) noexcept {
    return (i64{rect.position.x} * 2) + rect.size.x;
}

[[nodiscard]] i64 centerY2(const ScreenRect& rect) noexcept {
    return (i64{rect.position.y} * 2) + rect.size.y;
}

[[nodiscard]] i64 centerDistanceSquared(const ScreenRect& a, const ScreenRect& b) noexcept {
    const i64 dx = centerX2(a) - centerX2(b);
    const i64 dy = centerY2(a) - centerY2(b);
    return (dx * dx) + (dy * dy);
}

} // namespace

usize monitorWithLargestOverlap(std::span<const ScreenRect> monitors, const ScreenRect& window) {
    TESERRA_ASSERT(!monitors.empty(), "There is no monitor to choose from");
    usize best = 0;
    i64 bestArea = -1;
    for (usize index = 0; index < monitors.size(); ++index) {
        const i64 area = overlapArea(monitors[index], window);
        if (area > bestArea) {
            best = index;
            bestArea = area;
        }
    }
    if (bestArea > 0) {
        return best;
    }
    // Off every screen: the nearest one.
    best = 0;
    i64 bestDistance = centerDistanceSquared(monitors[0], window);
    for (usize index = 1; index < monitors.size(); ++index) {
        const i64 distance = centerDistanceSquared(monitors[index], window);
        if (distance < bestDistance) {
            best = index;
            bestDistance = distance;
        }
    }
    return best;
}

std::optional<VideoMode> closestVideoMode(std::span<const VideoMode> modes, VideoMode wanted) {
    if (modes.empty()) {
        return std::nullopt;
    }
    // (size difference, refresh difference, -refresh): the smallest tuple wins, and the first of equals.
    const auto score = [&wanted](const VideoMode& mode) {
        const i64 sizeDifference =
            std::abs(i64{mode.size.x} - i64{wanted.size.x}) + std::abs(i64{mode.size.y} - i64{wanted.size.y});
        const i64 refreshDifference =
            wanted.refreshRate == 0 ? 0 : std::abs(i64{mode.refreshRate} - i64{wanted.refreshRate});
        return std::tuple{sizeDifference, refreshDifference, -i64{mode.refreshRate}};
    };
    const VideoMode* best = &modes.front();
    for (const VideoMode& mode : modes.subspan(1)) {
        if (score(mode) < score(*best)) {
            best = &mode;
        }
    }
    return *best;
}

} // namespace teserra::platform
