// The Goblin Chief's moves (#492) and the weathers' attacks (#493).

#include "chief.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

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
    CHECK(nextMove(ChiefMove::Walk, 6.0F, false) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Charge, 6.0F, false) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, false) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Slam, 1.0F, false) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Charge, 12.0F, false) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Walk, 30.0F, true) == ChiefMove::Walk);
}

TEST_CASE("Lantern Rush: a weather's attack comes after the slam", "[lantern_rush][chief]") {
    CHECK(nextMove(ChiefMove::Charge, 6.0F, true) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F, true) == ChiefMove::Signature);
    CHECK(nextMove(ChiefMove::Signature, 6.0F, true) == ChiefMove::Charge);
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

TEST_CASE("Lantern Rush: a leap rises and comes down", "[lantern_rush][chief]") {
    CHECK(leapHeight(0.0F) == 0.0F);
    CHECK(leapHeight(0.5F) == balance::kLeapHeight);
    CHECK(leapHeight(1.0F) == 0.0F);
}
