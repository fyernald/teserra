// Kill streaks (#500): how they build, end and set off a frenzy.

#include "streak.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: quick kills build a streak that a lull ends", "[lantern_rush][streak]") {
    Streak streak;
    countKill(streak);
    countKill(streak);
    tickStreak(streak, balance::kStreakSeconds * 0.9F);
    countKill(streak); // in time: the wait starts over
    tickStreak(streak, balance::kStreakSeconds * 0.9F);
    CHECK(streak.kills == 3);
    tickStreak(streak, balance::kStreakSeconds * 0.2F);
    CHECK(streak.kills == 0);
}

namespace {

// How many of `kills` more in a row set off a frenzy.
teserra::u32 frenziesIn(Streak& streak, teserra::u32 kills) {
    teserra::u32 frenzies = 0;
    for (teserra::u32 i = 0; i < kills; ++i) {
        frenzies += countKill(streak) ? 1U : 0U;
    }
    return frenzies;
}

} // namespace

TEST_CASE("Lantern Rush: a long streak sets off a frenzy that runs out", "[lantern_rush][streak]") {
    Streak streak;
    CHECK(frenziesIn(streak, balance::kFrenzyEvery - 1) == 0);
    CHECK(frenziesIn(streak, 1) == 1);
    // Nothing more while it lasts, however many fall.
    CHECK(frenziesIn(streak, 500) == 0);
    // It runs out; the streak goes on, and the next takes twice as many.
    streak.left = 100.0F;
    tickStreak(streak, balance::kFrenzySeconds + 0.1F);
    CHECK_FALSE(streak.frenzied());
    CHECK(frenziesIn(streak, (balance::kFrenzyEvery * 2) - 1) == 0);
    CHECK(frenziesIn(streak, 1) == 1);
    // A lull starts over.
    tickStreak(streak, 200.0F);
    CHECK(frenziesIn(streak, balance::kFrenzyEvery) == 1);
}
