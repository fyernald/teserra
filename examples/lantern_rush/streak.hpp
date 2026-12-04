#pragma once

// Kill streaks (#500): goblins felled one after another build a streak, and a long one sets off a short
// frenzy of faster arrows and richer gold. Plain functions, tested on their own (streak_test.cpp).

#include <teserra/core/types.hpp>

#include <algorithm>

namespace lantern {

namespace balance {

/// A streak ends this long after its last kill.
inline constexpr teserra::f32 kStreakSeconds = 3.0F;
/// The HUD counts a streak from this long.
inline constexpr teserra::u32 kStreakShown = 5;
/// This many in a row set off a frenzy; each further one in the same streak takes as many more again than the
/// last, counted from when that ended. And how long a frenzy lasts.
inline constexpr teserra::u32 kFrenzyEvery = 40;
inline constexpr teserra::f32 kFrenzySeconds = 8.0F;
/// In a frenzy: the time between arrows, times this, and the gold of a fallen goblin, times this.
inline constexpr teserra::f32 kFrenzyInterval = 0.65F;
inline constexpr teserra::u32 kFrenzyGold = 2;

} // namespace balance

struct Streak {
    teserra::u32 kills = 0;
    teserra::f32 left = 0.0F;   ///< until it ends
    teserra::f32 frenzy = 0.0F; ///< seconds of frenzy left
    teserra::u32 toward = 0;    ///< kills toward the next frenzy
    teserra::u32 reached = 0;   ///< frenzies this streak has set off

    [[nodiscard]] bool frenzied() const noexcept { return frenzy > 0.0F; }
};

/// One more goblin felled; true if it sets off a frenzy.
inline bool countKill(Streak& streak) {
    ++streak.kills;
    streak.left = balance::kStreakSeconds;
    // A frenzy's own kills do not feed the next.
    if (streak.frenzied() || ++streak.toward < balance::kFrenzyEvery * (streak.reached + 1)) {
        return false;
    }
    streak.toward = 0;
    ++streak.reached;
    streak.frenzy = balance::kFrenzySeconds;
    return true;
}

/// `dt` seconds of the round pass.
inline void tickStreak(Streak& streak, teserra::f32 dt) {
    streak.frenzy = std::max(0.0F, streak.frenzy - dt);
    streak.left = std::max(0.0F, streak.left - dt);
    if (streak.left <= 0.0F) {
        streak.kills = 0;
        streak.toward = 0;
        streak.reached = 0;
    }
}

} // namespace lantern
