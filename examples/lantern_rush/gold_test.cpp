// A bag of gold's time on the ground (#481).

#include "gold.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: a bag lies still, then trembles faster and faster", "[lantern_rush][gold]") {
    CHECK(goldTremble(balance::kGoldSeconds) == 0.0F);
    CHECK(goldTremble(balance::kGoldTrembleSeconds) == 0.0F);
    float last = 0.0F;
    for (int step = 0; step < static_cast<int>(balance::kGoldTrembleSeconds * 2.0F); ++step) {
        const float left = balance::kGoldTrembleSeconds - 0.1F - (static_cast<float>(step) * 0.5F);
        CHECK(goldTremble(left) > last);
        last = goldTremble(left);
    }
    CHECK(goldTremble(0.0F) == balance::kGoldFastTremble);
}

TEST_CASE("Lantern Rush: a bag is whole until its last moment, then shrinks away", "[lantern_rush][gold]") {
    CHECK(goldSize(balance::kGoldSeconds) == 1.0F);
    CHECK(goldSize(balance::kGoldShrinkSeconds) == 1.0F);
    CHECK(goldSize(balance::kGoldShrinkSeconds * 0.5F) == 0.5F);
    CHECK(goldSize(0.0F) == 0.0F);
    CHECK(goldSize(-1.0F) == 0.0F);
}

TEST_CASE("Lantern Rush: a drawn bag speeds up", "[lantern_rush][gold]") {
    CHECK(goldSpeed(0.0F) == balance::kGoldFlySpeed);
    CHECK(goldSpeed(2.0F) > goldSpeed(1.0F));
}
