#pragma once

// More sounds from the same samples (#484): each play of a cue may take the next of a few tones, and gold
// gathered in quick succession climbs in steps. Every pitch stays within limits that never hurt the ears.

#include <teserra/core/types.hpp>

#include <algorithm>
#include <array>

namespace lantern {

/// No sound plays lower than this nor higher than that: neither muddy nor shrill.
inline constexpr teserra::f32 kLowestPitch = 0.86F;
inline constexpr teserra::f32 kHighestPitch = 1.17F;

/// The start pitch that, varied by `variation` (a share) either way by the engine, stays within the limits.
[[nodiscard]] constexpr teserra::f32 safePitch(teserra::f32 pitch, teserra::f32 variation) {
    return std::clamp(pitch, kLowestPitch / (1.0F - variation), kHighestPitch / (1.0F + variation));
}

/// The tones a cue walks through, so one sample seems to be several.
inline constexpr std::array<teserra::f32, 5> kTones{1.0F, 0.93F, 1.06F, 0.97F, 1.1F};

[[nodiscard]] constexpr teserra::f32 toneOf(teserra::u32 play) {
    return kTones[play % kTones.size()];
}

/// What each further gather in a row adds to the pitch, how many steps there are and how soon the next has to
/// come.
inline constexpr teserra::f32 kClimbStep = 0.03F;
inline constexpr teserra::u32 kClimbSteps = 5;
inline constexpr teserra::f32 kClimbSeconds = 0.6F;

/// The climb of a run of gathers.
struct Climb {
    teserra::u32 steps = 0;
    teserra::f32 since = 0.0F;

    void tick(teserra::f32 dt) noexcept {
        since += dt;
        if (since > kClimbSeconds) {
            steps = 0;
        }
    }
    /// The pitch of the gather happening now.
    teserra::f32 next() noexcept {
        const teserra::f32 pitch =
            1.0F + (kClimbStep * static_cast<teserra::f32>(std::min(steps, kClimbSteps)));
        ++steps;
        since = 0.0F;
        return pitch;
    }
};

} // namespace lantern
