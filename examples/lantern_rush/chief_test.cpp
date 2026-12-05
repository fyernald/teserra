// The Goblin Chief's moves (#492) and the weathers' attacks (#493).

#include "chief.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace lantern;

namespace {

// Ticks until something changes, for at most `most` seconds; returns it and the seconds it took.
ChiefStep next(ChiefMind& mind, float distance, float health, float& took, float most = 10.0F) {
    constexpr float kStep = 0.01F;
    const int ticks = static_cast<int>(most / kStep);
    for (int tick = 1; tick <= ticks; ++tick) {
        took = static_cast<float>(tick) * kStep;
        const ChiefStep step = tickChief(mind, kStep, distance, health, false);
        if (step.warned || step.acted || step.finished || step.enraged) {
            return step;
        }
    }
    took = most;
    return {};
}

} // namespace

TEST_CASE("Lantern Rush: a chief warns for half a second at least, acts and rests", "[lantern_rush][chief]") {
    ChiefMind mind;
    float took = 0.0F;
    ChiefStep step = next(mind, 6.0F, 1.0F, took);
    CHECK(step.warned);
    CHECK(mind.move == ChiefMove::Charge);
    step = next(mind, 6.0F, 1.0F, took);
    CHECK(step.acted);
    CHECK(took >= 0.5F);
    step = next(mind, 6.0F, 1.0F, took);
    CHECK(step.finished);
    CHECK(mind.stage == ChiefStage::Rest);
    CHECK(mind.left == balance::kChiefRest);
    for (const ChiefMove move : {ChiefMove::Charge, ChiefMove::Slam, ChiefMove::Signature}) {
        CHECK(warnSeconds(move) >= 0.5F);
        CHECK(actSeconds(move) > 0.0F);
    }
}

TEST_CASE("Lantern Rush: charge and slam take turns, and a charge needs room", "[lantern_rush][chief]") {
    CHECK(nextMove(ChiefMove::Walk, 6.0F, false, 1, 0) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Charge, 6.0F, false, 1, 0) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false, 1, 1) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Slam, 1.0F, false, 1, 1) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Charge, 12.0F, false, 1, 0) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Walk, 30.0F, true, 1, 0) == ChiefMove::Walk);
}

TEST_CASE("Lantern Rush: a weather's attack comes after the slam", "[lantern_rush][chief]") {
    CHECK(nextMove(ChiefMove::Charge, 6.0F, true, 1, 0) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, true, 1, 1) == ChiefMove::Signature);
    CHECK(nextMove(ChiefMove::Signature, 6.0F, true, 1, 0) == ChiefMove::Charge);
    CHECK(balance::kLightningDelay >= 0.5F);
}

TEST_CASE("Lantern Rush: flames go at the bearer and to both sides", "[lantern_rush][chief]") {
    const teserra::Vec2 aim{1.0F, 0.0F};
    CHECK(flameWay(aim, 1).x == Catch::Approx(1.0F));
    CHECK(flameWay(aim, 1).y == Catch::Approx(0.0F).margin(1.0e-5F));
    CHECK(flameWay(aim, 0).y < 0.0F);
    CHECK(flameWay(aim, 2).y > 0.0F);
}

TEST_CASE("Lantern Rush: the first bolt is on the bearer and the others near", "[lantern_rush][chief]") {
    const teserra::Vec2 bearer{10.0F, 4.0F};
    CHECK(boltSpot(bearer, 0, 0.7F, 0.9F) == bearer);
    for (int i = 0; i < 12; ++i) {
        const float roll = static_cast<float>(i) * 0.09F;
        CHECK(teserra::math::length(boltSpot(bearer, 1, roll, roll) - bearer) <= balance::kLightningScatter);
    }
}

TEST_CASE("Lantern Rush: a wave catches only those on its rim", "[lantern_rush][chief]") {
    const float radius = waveRadius(0.5F);
    CHECK(radius > waveRadius(0.0F));
    CHECK(waveCatches(radius, radius));
    CHECK_FALSE(waveCatches(radius, radius - 1.0F));
    CHECK_FALSE(waveCatches(radius, radius + 1.0F));
}

TEST_CASE("Lantern Rush: a chief far away only walks", "[lantern_rush][chief]") {
    ChiefMind mind;
    float took = 0.0F;
    const ChiefStep step = next(mind, 40.0F, 1.0F, took, 8.0F);
    CHECK_FALSE(step.warned);
    CHECK(mind.stage == ChiefStage::Rest);
}

TEST_CASE("Lantern Rush: a hurt chief rages once and rests less", "[lantern_rush][chief]") {
    ChiefMind mind;
    CHECK(tickChief(mind, 0.01F, 6.0F, 0.3F, false).enraged);
    CHECK_FALSE(tickChief(mind, 0.01F, 6.0F, 0.2F, false).enraged);
    float took = 0.0F;
    CHECK(next(mind, 6.0F, 0.2F, took).warned);
    CHECK(next(mind, 6.0F, 0.2F, took).acted);
    CHECK(next(mind, 6.0F, 0.2F, took).finished);
    CHECK(mind.left == balance::kChiefRageRest);
}

TEST_CASE("Lantern Rush: later chiefs are quicker, and rage quickens them more", "[lantern_rush][chief]") {
    // The first chief keeps all of its base times.
    CHECK(quickness(1, false) == 1.0F);
    CHECK(warnSeconds(ChiefMove::Charge) == balance::kChargeWarnSeconds);
    CHECK(warnSeconds(ChiefMove::Slam) == balance::kSlamWarnSeconds);
    CHECK(warnSeconds(ChiefMove::Signature) == balance::kSignatureWarnSeconds);
    CHECK(restSeconds(1, false) == balance::kChiefRest);
    CHECK(restSeconds(1, true) == balance::kChiefRageRest);
    for (const bool raging : {false, true}) {
        for (teserra::u32 number = 2; number < 40; ++number) {
            CHECK(quickness(number, raging) <= quickness(number - 1, raging));
            CHECK(quickness(number, raging) >= balance::kQuickestShare);
            CHECK(restSeconds(number, raging) <= restSeconds(number - 1, raging));
        }
    }
    CHECK(quickness(4, false) < quickness(1, false));
    for (teserra::u32 number = 1; number < 9; ++number) {
        CHECK(quickness(number, true) < quickness(number, false));
        CHECK(restSeconds(number, true) < restSeconds(number, false));
    }
    CHECK(quickness(1000, true) == balance::kQuickestShare);
}

TEST_CASE("Lantern Rush: no warning is shorter than half a second", "[lantern_rush][chief]") {
    for (const ChiefMove move : {ChiefMove::Charge, ChiefMove::Slam, ChiefMove::Signature}) {
        for (const bool raging : {false, true}) {
            for (teserra::u32 number = 1; number < 100; ++number) {
                CHECK(warnSeconds(move, number, raging) >= 0.5F);
                CHECK(warnSeconds(move, number, raging) <= warnSeconds(move));
            }
        }
        // Quick enough that the floor itself is reached by the quickest chief.
        CHECK(warnSeconds(move, 100, true) == Catch::Approx(std::max(0.5F, warnSeconds(move) * 0.6F)));
    }
    CHECK(warnSeconds(ChiefMove::Charge, 100, true) == 0.5F);
    CHECK(warnSeconds(ChiefMove::Slam, 4, false) < warnSeconds(ChiefMove::Slam));
}

TEST_CASE("Lantern Rush: a later chief's mind waits and warns by its number", "[lantern_rush][chief]") {
    ChiefMind mind;
    mind.number = 5;
    float took = 0.0F;
    CHECK(next(mind, 6.0F, 1.0F, took).warned);
    CHECK(mind.left == Catch::Approx(warnSeconds(mind.move, 5, false)));
    CHECK(next(mind, 6.0F, 1.0F, took).acted);
    CHECK(next(mind, 6.0F, 1.0F, took).finished);
    CHECK(mind.left == Catch::Approx(restSeconds(5, false)));
    CHECK(mind.left < balance::kChiefRest);
}

TEST_CASE("Lantern Rush: later chiefs make more moves a minute", "[lantern_rush][chief]") {
    // A move's whole turn at rest, warning and acting, a charge and a slam alternating.
    const auto movesPerMinute = [](teserra::u32 number, bool raging) {
        const float charge = warnSeconds(ChiefMove::Charge, number, raging) + actSeconds(ChiefMove::Charge);
        const float slam = warnSeconds(ChiefMove::Slam, number, raging) + actSeconds(ChiefMove::Slam);
        const float turn = restSeconds(number, raging) + ((charge + slam) / 2.0F);
        return 60.0F / turn;
    };
    for (const bool raging : {false, true}) {
        for (teserra::u32 number = 2; number < 20; ++number) {
            CHECK(movesPerMinute(number, raging) >= movesPerMinute(number - 1, raging));
        }
    }
    CHECK(movesPerMinute(4, false) > movesPerMinute(1, false));
    CHECK(movesPerMinute(4, true) > movesPerMinute(4, false));
}

TEST_CASE("Lantern Rush: later chiefs leap more often", "[lantern_rush][chief]") {
    // The first two leap once and go on, as before.
    CHECK(leapsInARow(1) == 1);
    CHECK(leapsInARow(2) == 1);
    CHECK(leapsInARow(3) == 2);
    CHECK(leapsInARow(5) == 2);
    CHECK(leapsInARow(6) == 3);
    for (teserra::u32 number = 2; number < 30; ++number) {
        CHECK(leapsInARow(number) >= leapsInARow(number - 1));
    }
    // A chief of the third leaps again after its first leap, and goes on after the second.
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false, 3, 1) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false, 3, 2) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, true, 3, 1) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, true, 3, 2) == ChiefMove::Signature);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false, 7, 2) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false, 7, 3) == ChiefMove::Charge);
    // Out of reach it only walks, however many leaps are owed.
    CHECK(nextMove(ChiefMove::Slam, 30.0F, false, 7, 1) == ChiefMove::Walk);
}

TEST_CASE("Lantern Rush: a chief's mind counts its leaps in a row", "[lantern_rush][chief]") {
    ChiefMind mind;
    mind.number = 3;
    float took = 0.0F;
    // A charge first from afar (nothing before it), then leaps, two in a row, then a charge again.
    std::vector<ChiefMove> moves;
    for (int turn = 0; turn < 8; ++turn) {
        const ChiefStep step = next(mind, 3.0F, 1.0F, took);
        REQUIRE(step.warned);
        moves.push_back(mind.move);
        CHECK(next(mind, 3.0F, 1.0F, took).acted);
        CHECK(next(mind, 3.0F, 1.0F, took).finished);
    }
    const std::vector<ChiefMove> want{ChiefMove::Charge, ChiefMove::Slam, ChiefMove::Slam,
                                      ChiefMove::Charge, ChiefMove::Slam, ChiefMove::Slam,
                                      ChiefMove::Charge, ChiefMove::Slam};
    CHECK(moves == want);
}

TEST_CASE("Lantern Rush: a leap lands on free ground, the nearest to where it was aimed",
          "[lantern_rush][chief]") {
    const auto everywhere = [](teserra::Vec2) { return true; };
    const teserra::Vec2 from{0.0F, 0.0F};
    // Free ground: exactly where aimed, or as far as the leap reaches.
    CHECK(landingSpot(from, {4.0F, 0.0F}, 10.0F, everywhere).x == Catch::Approx(4.0F));
    const teserra::Vec2 far = landingSpot(from, {30.0F, 0.0F}, 10.0F, everywhere);
    CHECK(far.x == Catch::Approx(10.0F));
    CHECK(far.y == Catch::Approx(0.0F));
    // A wall between does not stop it: only where it comes down matters.
    const auto wallBetween = [](teserra::Vec2 at) { return at.x < 2.0F || at.x > 3.0F; };
    CHECK(landingSpot(from, {6.0F, 0.0F}, 10.0F, wallBetween).x == Catch::Approx(6.0F));
    // Aimed into a wall: the nearest free ground, which is not in the wall.
    const auto blocked = [](teserra::Vec2 at) { return at.x < 5.0F || at.x > 6.0F; };
    const teserra::Vec2 beside = landingSpot(from, {5.4F, 0.0F}, 10.0F, blocked);
    CHECK(blocked(beside));
    CHECK(std::abs(beside.x - 5.4F) < 1.2F);
    // Of the free ground as near, the side toward the bearer's spot.
    const auto leftFree = [](teserra::Vec2 at) { return at.x < 5.0F || at.x > 5.8F; };
    const teserra::Vec2 left = landingSpot(from, {5.1F, 0.0F}, 10.0F, leftFree);
    CHECK(left.x < 5.0F);
    // Nowhere free near: it stays where it was.
    const auto nowhere = [](teserra::Vec2 at) { return std::abs(at.x) < 0.01F && std::abs(at.y) < 0.01F; };
    const teserra::Vec2 stay = landingSpot(from, {5.0F, 0.0F}, 10.0F, nowhere);
    CHECK(stay.x == 0.0F);
    CHECK(stay.y == 0.0F);
    // It never lands farther than the search from where it was aimed.
    const auto onlyFarAway = [](teserra::Vec2 at) { return at.x > 9.0F; };
    const teserra::Vec2 none = landingSpot(from, {5.0F, 0.0F}, 10.0F, onlyFarAway);
    CHECK(none.x == 0.0F);
}

TEST_CASE("Lantern Rush: a leap's progress follows the seconds it has left", "[lantern_rush][chief]") {
    CHECK(leapAlong(balance::kLeapSeconds) == 0.0F);
    CHECK(leapAlong(0.0F) == 1.0F);
    CHECK(leapAlong(balance::kLeapSeconds * 0.5F) == Catch::Approx(0.5F));
    CHECK(leapAlong(-1.0F) == 1.0F);
    CHECK(leapAlong(balance::kLeapSeconds * 2.0F) == 0.0F);
}

TEST_CASE("Lantern Rush: a chief burrows after some moves, from the second on, with room",
          "[lantern_rush][chief]") {
    CHECK(movesBetweenBurrows(2) == 5);
    CHECK(movesBetweenBurrows(4) == 5);
    CHECK(movesBetweenBurrows(5) == 4);
    for (teserra::u32 number = 2; number < 30; ++number) {
        CHECK(movesBetweenBurrows(number) <= movesBetweenBurrows(number - 1));
    }
    // Never the first chief, and not before the moves are made.
    CHECK_FALSE(burrowDue(1, 100, 8.0F));
    CHECK_FALSE(burrowDue(2, 4, 8.0F));
    CHECK(burrowDue(2, 5, 8.0F));
    CHECK(burrowDue(5, 4, 8.0F));
    // Only with room to follow the bearer and the bearer in reach.
    CHECK_FALSE(burrowDue(3, 9, balance::kBurrowFrom - 0.1F));
    CHECK(burrowDue(3, 9, balance::kBurrowFrom));
    CHECK(burrowDue(3, 9, balance::kChiefMoveReach));
    CHECK_FALSE(burrowDue(3, 9, balance::kChiefMoveReach + 0.1F));
}

TEST_CASE("Lantern Rush: a chief's mind burrows when it is due and starts counting again",
          "[lantern_rush][chief]") {
    ChiefMind mind;
    mind.number = 2;
    float took = 0.0F;
    std::vector<ChiefMove> moves;
    for (int turn = 0; turn < 12; ++turn) {
        REQUIRE(next(mind, 8.0F, 1.0F, took).warned);
        moves.push_back(mind.move);
        CHECK(next(mind, 8.0F, 1.0F, took).acted);
        CHECK(next(mind, 8.0F, 1.0F, took, 20.0F).finished);
    }
    // Five moves, then a burrow, then five more.
    CHECK(std::count(moves.begin(), moves.end(), ChiefMove::Burrow) == 2);
    CHECK(moves[5] == ChiefMove::Burrow);
    CHECK(moves[11] == ChiefMove::Burrow);
    // It burrows for the time of the sinking, the chase and the lock.
    CHECK(warnSeconds(ChiefMove::Burrow) >= 0.5F);
    CHECK(actSeconds(ChiefMove::Burrow) == balance::kBurrowChaseSeconds + balance::kBurrowLockSeconds);
}

TEST_CASE("Lantern Rush: the spot of a burrow locks for at least half a second", "[lantern_rush][chief]") {
    CHECK(balance::kBurrowLockSeconds >= 0.5F);
    const float total = actSeconds(ChiefMove::Burrow);
    CHECK_FALSE(burrowLocked(total));
    CHECK_FALSE(burrowLocked(balance::kBurrowLockSeconds + 0.01F));
    CHECK(burrowLocked(balance::kBurrowLockSeconds));
    CHECK(burrowLocked(0.0F));
}

TEST_CASE("Lantern Rush: a burrowing chief follows the bearer fast, and stops when locked",
          "[lantern_rush][chief]") {
    const teserra::Vec2 from{0.0F, 0.0F};
    const teserra::Vec2 step = burrowStep(from, {10.0F, 0.0F}, 0.1F, false);
    CHECK(step.x == Catch::Approx(balance::kBurrowSpeed * 0.1F));
    CHECK(step.y == Catch::Approx(0.0F));
    // Faster than the bearer walks, so it closes the gap, but not so fast that a dash does not outrun it.
    CHECK(balance::kBurrowSpeed > 4.5F);
    // It does not overshoot, and stands still on the bearer and when locked.
    CHECK(burrowStep(from, {0.2F, 0.0F}, 1.0F, false).x == Catch::Approx(0.2F));
    CHECK(burrowStep(from, from, 1.0F, false).x == 0.0F);
    CHECK(burrowStep(from, {10.0F, 0.0F}, 0.1F, true).x == 0.0F);
    const teserra::Vec2 diagonal = burrowStep(from, {3.0F, 4.0F}, 0.1F, false);
    CHECK(std::hypot(diagonal.x, diagonal.y) == Catch::Approx(balance::kBurrowSpeed * 0.1F));
    CHECK(diagonal.x / diagonal.y == Catch::Approx(0.75F));
}

TEST_CASE("Lantern Rush: the mark of a burrow grows until its spot locks", "[lantern_rush][chief]") {
    const float total = actSeconds(ChiefMove::Burrow);
    CHECK(burrowMarkRadius(total) == Catch::Approx(balance::kBurrowMarkFrom));
    CHECK(burrowMarkRadius(balance::kBurrowLockSeconds) == Catch::Approx(balance::kBurstRadius));
    CHECK(burrowMarkRadius(0.0F) == Catch::Approx(balance::kBurstRadius));
    float last = 0.0F;
    for (int step = 0; step <= 100; ++step) {
        const float left = total * (1.0F - (static_cast<float>(step) / 100.0F));
        CHECK(burrowMarkRadius(left) >= last);
        last = burrowMarkRadius(left);
    }
}

TEST_CASE("Lantern Rush: a burst hurts and throws back whoever is on its spot", "[lantern_rush][chief]") {
    const teserra::Vec2 spot{5.0F, 5.0F};
    CHECK(burstHits(spot, spot));
    CHECK(burstHits(spot, {5.0F + balance::kBurstRadius - 0.1F, 5.0F}));
    CHECK_FALSE(burstHits(spot, {5.0F + balance::kBurstRadius + 0.1F, 5.0F}));
    // Thrown straight away from the spot, the same far whichever way.
    const teserra::Vec2 right = burstKnock(spot, {6.0F, 5.0F});
    CHECK(right.x == Catch::Approx(balance::kBurstKnock));
    CHECK(right.y == Catch::Approx(0.0F));
    const teserra::Vec2 up = burstKnock(spot, {5.0F, 3.0F});
    CHECK(up.x == Catch::Approx(0.0F));
    CHECK(up.y == Catch::Approx(-balance::kBurstKnock));
    const teserra::Vec2 slant = burstKnock(spot, {7.0F, 8.0F});
    CHECK(std::hypot(slant.x, slant.y) == Catch::Approx(balance::kBurstKnock));
    // On the very spot it goes somewhere all the same.
    CHECK(std::hypot(burstKnock(spot, spot).x, burstKnock(spot, spot).y) ==
          Catch::Approx(balance::kBurstKnock));
    // The knock takes the bearer out of the burst.
    CHECK_FALSE(burstHits(spot, spot + burstKnock(spot, {6.0F, 5.0F})));
}

TEST_CASE("Lantern Rush: clones come from the third chief, every third move, up to three",
          "[lantern_rush][chief]") {
    CHECK(cloneCount(1, false) == 0);
    CHECK(cloneCount(2, true) == 0);
    CHECK(cloneCount(3, false) == 1);
    CHECK(cloneCount(4, false) == 1);
    CHECK(cloneCount(5, false) == 2);
    CHECK(cloneCount(3, true) == 2);
    CHECK(cloneCount(5, true) == 3);
    for (teserra::u32 number = 1; number < 40; ++number) {
        CHECK(cloneCount(number, true) <= balance::kCloneMost);
        CHECK(cloneCount(number, true) >= cloneCount(number, false));
        CHECK(cloneCount(number, false) >= cloneCount(number == 1 ? 1 : number - 1, false));
    }
    // Every third move, never before the first.
    CHECK_FALSE(cloneDue(0));
    CHECK_FALSE(cloneDue(1));
    CHECK_FALSE(cloneDue(2));
    CHECK(cloneDue(3));
    CHECK_FALSE(cloneDue(4));
    CHECK(cloneDue(6));
}

TEST_CASE("Lantern Rush: a clone is gone after a few seconds and at any hit", "[lantern_rush][chief]") {
    CHECK_FALSE(cloneExpired(0.0F));
    CHECK_FALSE(cloneExpired(balance::kCloneSeconds - 0.01F));
    CHECK(cloneExpired(balance::kCloneSeconds));
    // A clone lives the whole of the longest move at the longest, and goes with its move.
    CHECK(balance::kCloneSeconds > warnSeconds(ChiefMove::Slam) + actSeconds(ChiefMove::Slam));
    CHECK(balance::kCloneSeconds > warnSeconds(ChiefMove::Charge) + actSeconds(ChiefMove::Charge));
    CHECK(cloneVanishes(0.1F));
    CHECK(cloneVanishes(500.0F));
    CHECK_FALSE(cloneVanishes(0.0F));
}

TEST_CASE("Lantern Rush: clones appear round the chief, a ring's distance away", "[lantern_rush][chief]") {
    const teserra::Vec2 center{20.0F, 20.0F};
    for (teserra::u32 count = 1; count <= balance::kCloneMost; ++count) {
        for (teserra::u32 index = 0; index < count; ++index) {
            const teserra::Vec2 spot = cloneSpot(center, index, count);
            // Flattened as the view is wider than it is tall, never nearer than 3/4 of the ring.
            const float away = std::hypot(spot.x - center.x, spot.y - center.y);
            CHECK(away <= balance::kCloneRing + 0.001F);
            CHECK(away >= balance::kCloneRing * 0.75F - 0.001F);
            for (teserra::u32 other = index + 1; other < count; ++other) {
                const teserra::Vec2 there = cloneSpot(center, other, count);
                CHECK(std::hypot(spot.x - there.x, spot.y - there.y) > 1.0F);
            }
        }
    }
}

TEST_CASE("Lantern Rush: a chief's mind counts the moves it makes", "[lantern_rush][chief]") {
    ChiefMind mind;
    mind.number = 3;
    float took = 0.0F;
    std::vector<bool> due;
    for (int turn = 0; turn < 6; ++turn) {
        REQUIRE(next(mind, 3.0F, 1.0F, took).warned);
        due.push_back(cloneDue(mind.made));
        CHECK(next(mind, 3.0F, 1.0F, took).acted);
        CHECK(next(mind, 3.0F, 1.0F, took).finished);
    }
    CHECK(mind.made == 6);
    const std::vector<bool> want{false, false, true, false, false, true};
    CHECK(due == want);
}

TEST_CASE("Lantern Rush: a leap rises and comes down", "[lantern_rush][chief]") {
    CHECK(leapHeight(0.0F) == 0.0F);
    CHECK(leapHeight(0.5F) == balance::kLeapHeight);
    CHECK(leapHeight(1.0F) == 0.0F);
}
