// The Goblin Chief's moves (#492).

#include "chief.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

namespace {

// Ticks until something changes, for at most `most` seconds; returns it and the seconds it took.
ChiefStep next(ChiefMind& mind, float distance, float health, float& took, float most = 10.0F) {
    constexpr float kStep = 0.01F;
    for (took = kStep; took < most; took += kStep) {
        const ChiefStep step = tickChief(mind, kStep, distance, health);
        if (step.warned || step.acted || step.finished || step.enraged) {
            return step;
        }
    }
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
    for (const ChiefMove move : {ChiefMove::Charge, ChiefMove::Slam}) {
        CHECK(warnSeconds(move) >= 0.5F);
        CHECK(actSeconds(move) > 0.0F);
    }
}

TEST_CASE("Lantern Rush: charge and slam take turns, and a charge needs room", "[lantern_rush][chief]") {
    CHECK(nextMove(ChiefMove::Walk, 6.0F) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Charge, 6.0F) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Slam, 6.0F) == ChiefMove::Charge);
    CHECK(nextMove(ChiefMove::Slam, 1.0F) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Charge, 12.0F) == ChiefMove::Slam);
    CHECK(nextMove(ChiefMove::Walk, 30.0F) == ChiefMove::Walk);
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
    CHECK(tickChief(mind, 0.01F, 6.0F, 0.3F).enraged);
    CHECK_FALSE(tickChief(mind, 0.01F, 6.0F, 0.2F).enraged);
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
