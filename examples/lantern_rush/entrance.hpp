#pragma once

// A Goblin Chief's entrance (#511): when it appears the round stands still, the camera glides to it, holds,
// and glides back to the bearer. Here the timings and the path of the camera, as plain functions tested on
// their own (entrance_test.cpp); gameplay.cpp runs it.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

namespace lantern {

namespace balance {

/// Seconds the camera takes to reach the chief, to hold on it, and to come back: all in real time.
inline constexpr teserra::f32 kEntranceGlide = 0.9F;
inline constexpr teserra::f32 kEntranceHold = 2.0F;
inline constexpr teserra::f32 kEntranceSeconds = (2.0F * kEntranceGlide) + kEntranceHold;
/// How hard the screen shakes as the chief appears (the camera's trauma goes up by this much).
inline constexpr teserra::f32 kEntranceShake = 1.0F;

} // namespace balance

/// How far the camera is from the bearer toward the chief (0 to 1) `seconds` into the entrance: it glides
/// out, stays, and glides back, each glide eased at both ends.
[[nodiscard]] constexpr teserra::f32 entranceAlong(teserra::f32 seconds) {
    constexpr teserra::f32 kGlide = balance::kEntranceGlide;
    const auto ease = [](teserra::f32 t) { return t * t * (3.0F - (2.0F * t)); };
    if (seconds <= 0.0F || seconds >= balance::kEntranceSeconds) {
        return 0.0F;
    }
    if (seconds < kGlide) {
        return ease(seconds / kGlide);
    }
    if (seconds < kGlide + balance::kEntranceHold) {
        return 1.0F;
    }
    return ease(1.0F - ((seconds - kGlide - balance::kEntranceHold) / kGlide));
}

/// Whether the entrance is over `seconds` into it.
[[nodiscard]] constexpr bool entranceDone(teserra::f32 seconds) {
    return seconds >= balance::kEntranceSeconds;
}

/// Where the camera looks `seconds` into the entrance, before the island's edges hold it in.
[[nodiscard]] inline teserra::Vec2 entranceCamera(teserra::Vec2 bearer, teserra::Vec2 chief,
                                                  teserra::f32 seconds) {
    return bearer + ((chief - bearer) * entranceAlong(seconds));
}

} // namespace lantern
