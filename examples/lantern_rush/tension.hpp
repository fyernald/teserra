#pragma once

// The tension of a Goblin Chief's fight (#512): while a chief lives the vignette pulses red with a heartbeat
// that quickens as the chief's health falls, the music runs a little faster, and the chief's steps shake the
// ground. All of it comes with the chief and goes with it. Here the rules, as plain functions tested on their
// own (tension_test.cpp); tension.cpp runs them.

#include <teserra/core/types.hpp>

#include <algorithm>
#include <cmath>

namespace lantern {

namespace balance {

/// The heartbeat's beats a minute with the chief at full health, and with it nearly dead.
inline constexpr teserra::f32 kHeartbeatSlow = 66.0F;
inline constexpr teserra::f32 kHeartbeatFast = 126.0F;
/// How fast the tension comes up with a chief and dies down without one, a share of the whole a second.
inline constexpr teserra::f32 kTensionRise = 1.0F / 1.5F;
inline constexpr teserra::f32 kTensionFall = 1.0F / 1.0F;
/// The music's pitch at most, and the share of the vignette's own strength the pulse reaches.
inline constexpr teserra::f32 kMusicFaster = 0.08F;
inline constexpr teserra::f32 kTensionVignette = 0.3F;
/// The chief's steps while it walks: seconds between two, and the shake of one.
inline constexpr teserra::f32 kChiefStepSeconds = 0.55F;
inline constexpr teserra::f32 kChiefStepShake = 0.22F;
/// No flash comes faster than this many a second.
inline constexpr teserra::f32 kMostFlashesPerSecond = 3.0F;

} // namespace balance

/// The heartbeat's beats a minute with the chief's health at `share` (1 full, 0 gone): faster the lower it
/// is.
[[nodiscard]] constexpr teserra::f32 heartbeatBpm(teserra::f32 share) {
    const teserra::f32 left = std::clamp(share, 0.0F, 1.0F);
    return balance::kHeartbeatFast + ((balance::kHeartbeatSlow - balance::kHeartbeatFast) * left);
}

/// Seconds between two beats.
[[nodiscard]] constexpr teserra::f32 heartbeatSeconds(teserra::f32 share) {
    return 60.0F / heartbeatBpm(share);
}

/// The tension (0 to 1) after `dt` seconds with or without a chief: it rises and dies down, never jumping.
[[nodiscard]] constexpr teserra::f32 tensionStep(teserra::f32 tension, bool chiefLives, teserra::f32 dt) {
    return chiefLives ? std::min(1.0F, tension + (balance::kTensionRise * dt))
                      : std::max(0.0F, tension - (balance::kTensionFall * dt));
}

/// The music's pitch under `tension`.
[[nodiscard]] constexpr teserra::f32 musicPitch(teserra::f32 tension) {
    return 1.0F + (balance::kMusicFaster * std::clamp(tension, 0.0F, 1.0F));
}

/// How strong the red of the vignette is `since` seconds after a beat, with `tension`: a quick rise and a
/// slower fade over the beat, none without a beat or without tension. One flash to a beat.
[[nodiscard]] inline teserra::f32 tensionVignette(teserra::f32 tension, teserra::f32 since) {
    if (since < 0.0F) {
        return 0.0F;
    }
    const teserra::f32 attack = std::min(1.0F, since / 0.05F);
    return balance::kTensionVignette * std::clamp(tension, 0.0F, 1.0F) * attack * std::exp(-since * 5.0F);
}

} // namespace lantern
