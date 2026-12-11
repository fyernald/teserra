#pragma once

// The Orbit card (#441): shields that circle the bearer, burn the goblins they touch and stop the blobs the
// spitters spit. Only the rules are here, plain functions tested on their own (orbit_test.cpp); orbit.cpp
// moves the orbs.

#include <teserra/core/types.hpp>

#include "balance.hpp"
#include "evolve.hpp"

#include <algorithm>
#include <cmath>

namespace lantern {

namespace balance {

/// The most orbs there can be (the card's last level, kOrbitLevels, is in balance.hpp).
inline constexpr teserra::u32 kMaxOrbs = 6;
/// How far the orbs circle from the bearer (units), and how fast (turns a second).
inline constexpr teserra::f32 kOrbitRadius = 1.9F;
inline constexpr teserra::f32 kOrbitTurnsPerSecond = 0.45F;
/// A goblin this near an orb's middle is hurt, and a blob this near is stopped.
inline constexpr teserra::f32 kOrbReach = 0.6F;
inline constexpr teserra::f32 kOrbBlockReach = 0.65F;
/// Orbs hurt what they touch this often (seconds).
inline constexpr teserra::f32 kOrbTick = 0.4F;

/// How many orbs the card has at `level`: two at the first, one more with each level, and one more once the
/// Guardian Ring has evolved (#441).
[[nodiscard]] constexpr teserra::u32 orbCount(teserra::u32 level, bool ring = false) {
    return level == 0 ? 0 : std::min(level + 1 + (ring ? 1U : 0U), kMaxOrbs);
}

/// What one touch of an orb does: the Guardian Ring makes it hit harder.
[[nodiscard]] constexpr teserra::f32 orbDamage(teserra::u32 level, bool ring = false) {
    return (2.0F + (1.5F * static_cast<teserra::f32>(level))) * (ring ? kRingDamage : 1.0F);
}

} // namespace balance

/// Where orb number `index` of `count` is, as a step from the bearer: evenly round a ring, `turns` of the way
/// round it (the turns may be any size, only the part after the point counts).
struct OrbStep {
    teserra::f32 x = 0.0F;
    teserra::f32 y = 0.0F;
};

[[nodiscard]] inline OrbStep orbStep(teserra::u32 index, teserra::u32 count, teserra::f32 turns) {
    constexpr teserra::f32 kTau = 6.2831853F;
    const teserra::f32 angle = kTau * ((static_cast<teserra::f32>(index) / static_cast<teserra::f32>(count)) +
                                       (turns - std::floor(turns)));
    return {.x = std::cos(angle) * balance::kOrbitRadius, .y = std::sin(angle) * balance::kOrbitRadius};
}

/// Whether a blob `distance` from an orb's middle is stopped by it.
[[nodiscard]] constexpr bool orbBlocks(teserra::f32 distance) {
    return distance <= balance::kOrbBlockReach;
}

} // namespace lantern
