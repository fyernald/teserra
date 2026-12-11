#pragma once

// The spitter (#441): a goblin that stops at a distance and spits slow green blobs at the bearer, who has to
// dodge them or dash through. The rules are plain functions tested on their own (spit_test.cpp); spit.cpp
// flies the blobs and makes the spitters spit. A stress run keeps a share of its goblins spitters, so the
// blobs of both sides pile up.

#include <teserra/core/types.hpp>

#include <algorithm>

namespace lantern {

namespace balance {

/// The heat from which spitters join the crowd (the wisps join at 2.5), and when a demo meets them.
inline constexpr teserra::f32 kSpittersFromHeat = 3.0F;
inline constexpr teserra::f32 kDemoSpittersFromHeat = 0.4F;
/// The share of the crowd they are once they join, taken before the other kinds.
inline constexpr teserra::f32 kSpitterShare = 0.1F;
/// Every how many goblins of a stress run is a spitter.
inline constexpr teserra::u32 kStressSpitterEvery = 4;
/// A spitter walks until the bearer is this far, then stands and spits.
inline constexpr teserra::f32 kSpitRange = 7.0F;
/// It spits again after this many seconds, between 0.6 and 1.4 times that so a group does not spit in step.
inline constexpr teserra::f32 kSpitEvery = 2.6F;
/// A blob's speed (units a second), how long it flies, what it takes from the bearer and how near it must
/// pass to hit.
inline constexpr teserra::f32 kSpitSpeed = 5.5F;
inline constexpr teserra::f32 kSpitSeconds = 3.2F;
inline constexpr teserra::f32 kSpitDamage = 6.0F;
inline constexpr teserra::f32 kSpitReach = 0.45F;
/// No more blobs than this fly at once, however many spit.
inline constexpr teserra::u32 kMaxSpits = 2500;

} // namespace balance

/// A blob in flight.
struct Spit {
    teserra::f32 vx = 0.0F;
    teserra::f32 vy = 0.0F;
    /// Seconds it still flies.
    teserra::f32 life = balance::kSpitSeconds;
    teserra::f32 damage = balance::kSpitDamage;
};

/// Whether the crowd makes a spitter at `heat`, given a roll in [0, 1) of its own.
[[nodiscard]] constexpr bool spitterJoins(teserra::f32 heat, teserra::f32 fromHeat, teserra::f32 roll) {
    return heat >= fromHeat && roll < balance::kSpitterShare;
}

/// Whether the goblin number `index` of a stress run (counting from 0) is a spitter.
[[nodiscard]] constexpr bool stressSpitter(teserra::u32 index) {
    return index % balance::kStressSpitterEvery == 0;
}

/// Whether a spitter `distance` from the bearer stands still: it has come as near as it means to.
[[nodiscard]] constexpr bool spitterStands(teserra::f32 distance) {
    return distance <= balance::kSpitRange;
}

/// Whether a spitter `distance` from the bearer may spit: a little beyond its range, so it can spit as it
/// stops, but never from across the island.
[[nodiscard]] constexpr bool spitterMaySpit(teserra::f32 distance) {
    return distance <= balance::kSpitRange * 1.25F;
}

/// Seconds to the next spit, from a roll in [0, 1).
[[nodiscard]] constexpr teserra::f32 spitDelay(teserra::f32 roll) {
    return balance::kSpitEvery * (0.6F + (0.8F * std::clamp(roll, 0.0F, 1.0F)));
}

/// Whether a blob at distance `distance` from the bearer hits.
[[nodiscard]] constexpr bool spitHits(teserra::f32 distance) {
    return distance <= balance::kSpitReach;
}

} // namespace lantern
