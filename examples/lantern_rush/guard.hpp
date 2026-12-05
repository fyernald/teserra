#pragma once

// The shield goblin (#517): it holds a shield toward the bearer. Arrows that come at the shield do nothing
// and wear it down; after a few the shield breaks and it is a goblin like the others. Arrows from the side or
// from behind hurt it. Only the rules are here, plain functions tested on their own (guard_test.cpp);
// gameplay.cpp applies them.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <cmath>

namespace lantern {

namespace balance {

/// The heat from which shield goblins join, after the wisps (2.5) and the brutes (5); a demo shows them far
/// sooner.
inline constexpr teserra::f32 kGuardFromHeat = 7.0F;
inline constexpr teserra::f32 kDemoGuardFromHeat = 2.0F;
/// The share of the crowd they are once they join.
inline constexpr teserra::f32 kGuardShare = 0.1F;
/// How many arrows the shield takes before it breaks.
inline constexpr teserra::u32 kGuardHits = 4;
/// Half the width of the shield, as an angle either side of the way it faces (a little over sixty degrees).
inline constexpr teserra::f32 kGuardHalfArc = 1.05F;

} // namespace balance

/// Whether the crowd's roll `roll` in [0, 1) at `heat` makes a shield goblin: it takes the slice of the roll
/// above the wisps' share (`wispShare`), so the other kinds keep their own.
[[nodiscard]] constexpr bool guardJoins(teserra::f32 heat, teserra::f32 fromHeat, teserra::f32 roll,
                                        teserra::f32 wispShare) {
    return heat >= fromHeat && roll >= wispShare && roll < wispShare + balance::kGuardShare;
}

/// Whether a shield held along `way` (toward the bearer) takes an arrow that flies along `travel`: when the
/// arrow comes at the face of the shield, within kGuardHalfArc of straight on. Without a way or a flight
/// nothing is taken.
[[nodiscard]] inline bool shieldBlocks(teserra::Vec2 way, teserra::Vec2 travel) {
    const teserra::f32 wayLength = std::sqrt((way.x * way.x) + (way.y * way.y));
    const teserra::f32 travelLength = std::sqrt((travel.x * travel.x) + (travel.y * travel.y));
    if (wayLength < 1.0e-4F || travelLength < 1.0e-4F) {
        return false;
    }
    // The arrow flies against the way the shield faces when it comes at it.
    const teserra::f32 straight = -((way.x * travel.x) + (way.y * travel.y)) / (wayLength * travelLength);
    return straight >= std::cos(balance::kGuardHalfArc);
}

/// The hits a shield has left after taking one.
[[nodiscard]] constexpr teserra::u32 shieldAfterHit(teserra::u32 hits) {
    return hits > 0 ? hits - 1 : 0;
}

} // namespace lantern
