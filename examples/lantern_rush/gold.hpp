#pragma once

// A bag of gold's time on the ground (#481): how long it lies, how it trembles before it is gone, and how
// fast it flies once the bearer draws it in. Plain functions, tested on their own (gold_test.cpp); gold.cpp
// runs them.

#include <teserra/core/types.hpp>

#include <algorithm>

namespace lantern {

namespace balance {

/// How long a bag lies; its last seconds it trembles, and its last moment it shrinks away.
inline constexpr teserra::f32 kGoldSeconds = 20.0F;
inline constexpr teserra::f32 kGoldTrembleSeconds = 7.0F;
inline constexpr teserra::f32 kGoldShrinkSeconds = 0.6F;
/// How far a trembling bag swings to each side, and how often a second at first and at the end.
inline constexpr teserra::f32 kGoldSway = 0.06F;
inline constexpr teserra::f32 kGoldSlowTremble = 2.5F;
inline constexpr teserra::f32 kGoldFastTremble = 13.0F;
/// The bags there are; when all are out, the oldest is used again for the next, so a horde's gold never piles
/// up without end. Far above what a round leaves lying: every fallen goblin has its own.
inline constexpr teserra::u32 kMaxGold = 1500;
/// A drawn bag's speed, and what each second of its flight adds, so even a far one arrives.
inline constexpr teserra::f32 kGoldFlySpeed = 12.0F;
inline constexpr teserra::f32 kGoldFlyGain = 16.0F;

} // namespace balance

/// Swings a second of a bag with `left` seconds: none until its last ones, then faster toward the end.
[[nodiscard]] constexpr teserra::f32 goldTremble(teserra::f32 left) {
    if (left >= balance::kGoldTrembleSeconds) {
        return 0.0F;
    }
    const teserra::f32 near = 1.0F - (std::max(left, 0.0F) / balance::kGoldTrembleSeconds);
    return balance::kGoldSlowTremble +
           ((balance::kGoldFastTremble - balance::kGoldSlowTremble) * near * near);
}

/// A bag's size with `left` seconds: whole while it lies, shrinking to nothing in its last moment.
[[nodiscard]] constexpr teserra::f32 goldSize(teserra::f32 left) {
    return std::clamp(left / balance::kGoldShrinkSeconds, 0.0F, 1.0F);
}

/// How fast a drawn bag flies after `flight` seconds, in units a second.
[[nodiscard]] constexpr teserra::f32 goldSpeed(teserra::f32 flight) {
    return balance::kGoldFlySpeed + (balance::kGoldFlyGain * flight);
}

} // namespace lantern
