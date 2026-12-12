#pragma once

// The choices behind Window::setMode() that do not need a window system
// (docs/architecture/platform-abstraction.md #window-modes), so they are tested without one.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/window.hpp>

#include <optional>
#include <span>

namespace teserra::platform {

/// A rectangle on the virtual desktop, in screen coordinates.
struct ScreenRect {
    IVec2 position{0};
    UVec2 size{0U};
};

/// The index of the rectangle of `monitors` that overlaps `window` most. A window that overlaps none (it
/// is off every screen) takes the monitor whose center is nearest to its own, and a tie goes to the lower
/// index, which is the primary monitor. `monitors` must not be empty.
[[nodiscard]] usize monitorWithLargestOverlap(std::span<const ScreenRect> monitors, const ScreenRect& window);

/// The mode of `modes` closest to `wanted`: the smallest difference in width plus height first, then in
/// refresh rate, and among equals the higher refresh rate (a wanted rate of 0 means "the best"). Nothing if
/// `modes` is empty.
[[nodiscard]] std::optional<VideoMode> closestVideoMode(std::span<const VideoMode> modes, VideoMode wanted);

} // namespace teserra::platform
