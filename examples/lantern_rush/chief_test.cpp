// The Goblin Chief's moves (#492) and the weathers' attacks (#493).

#include "chief.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("Lantern Rush: a leap rises and comes down", "[lantern_rush][chief]") {
    CHECK(leapHeight(0.0F) == 0.0F);
    CHECK(leapHeight(0.5F) == balance::kLeapHeight);
    CHECK(leapHeight(1.0F) == 0.0F);
}
