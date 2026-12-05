// Hit-stops (#507): the short ones are kept apart, the long ones always happen.

#include "hitstop.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: a crowd of barrel goblins freezes the round only now and then", "[lantern_rush]") {
    HitStops stops;
    CHECK(allowedHitStop(stops, 0.04F, 0.0F) == 0.04F); // the first one of a round has its punch
    CHECK(allowedHitStop(stops, 0.04F, 0.2F) == 0.0F);
    CHECK(allowedHitStop(stops, 0.04F, balance::kSmallHitStopGap - 0.01F) == 0.0F);
    CHECK(allowedHitStop(stops, 0.04F, balance::kSmallHitStopGap) == 0.04F);
}

TEST_CASE("Lantern Rush: a chief's freezes always happen", "[lantern_rush]") {
    HitStops stops;
    CHECK(allowedHitStop(stops, 0.04F, 10.0F) == 0.04F);
    CHECK(allowedHitStop(stops, 0.07F, 10.1F) == 0.07F);
    CHECK(allowedHitStop(stops, 0.3F, 10.1F) == 0.3F);
    // And they do not push the next small one back.
    CHECK(allowedHitStop(stops, 0.04F, 10.0F + balance::kSmallHitStopGap) == 0.04F);
}

TEST_CASE("Lantern Rush: nothing asked, nothing frozen", "[lantern_rush]") {
    HitStops stops;
    CHECK(allowedHitStop(stops, 0.0F, 5.0F) == 0.0F);
    CHECK(allowedHitStop(stops, 0.04F, 5.0F) == 0.04F);
}
