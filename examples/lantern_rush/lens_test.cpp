// The lens effects' rules (lens.hpp): how a hit and a blast show, where they land in the picture and which
// fires shimmer.

#include "lens.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

using Catch::Approx;
using teserra::Vec2;
namespace balance = lantern::balance;

TEST_CASE("Lantern Rush: a hit shows at once and is soon gone", "[lantern_rush][lens]") {
    CHECK(lantern::hurtPulse(-1.0F) == 0.0F);
    CHECK(lantern::hurtPulse(0.0F) == Approx(1.0F));
    CHECK(lantern::hurtPulse(balance::kHurtPulseSeconds * 0.5F) < 0.5F);
    CHECK(lantern::hurtPulse(balance::kHurtPulseSeconds) == 0.0F);
}

TEST_CASE("Lantern Rush: a blast's ring spreads as it fades", "[lantern_rush][lens]") {
    lantern::Ripple ripple{.size = balance::kBarrelRipple};
    CHECK(lantern::ripplePush(ripple) == Approx(balance::kBarrelRipple.push));
    CHECK(lantern::rippleReach(ripple) == Approx(0.0F));
    ripple.age = balance::kRippleSeconds * 0.5F;
    CHECK(lantern::ripplePush(ripple) < balance::kBarrelRipple.push);
    CHECK(lantern::rippleReach(ripple) > balance::kBarrelRipple.reach * 0.5F);
    ripple.age = balance::kRippleSeconds;
    CHECK(lantern::ripplePush(ripple) == 0.0F);
    CHECK(lantern::rippleReach(ripple) == Approx(balance::kBarrelRipple.reach));
}

TEST_CASE("Lantern Rush: faint rings never push out strong ones", "[lantern_rush][lens]") {
    lantern::Ripples ripples{};
    for (std::size_t i = 0; i < ripples.size(); ++i) {
        lantern::addRipple(ripples, Vec2{static_cast<float>(i), 0.0F}, balance::kChiefRipple);
    }
    const lantern::balance::RippleSize faint{.reach = 2.0F, .push = 3.0F};
    lantern::addRipple(ripples, Vec2{9.0F}, faint);
    CHECK(std::ranges::none_of(ripples, [](const auto& each) { return each.at.x == 9.0F; }));

    // Once the strong ones have faded below it, it takes the place of the one pushing least.
    lantern::ageRipples(ripples, balance::kRippleSeconds * 0.8F);
    ripples[2].age = balance::kRippleSeconds * 0.9F;
    lantern::addRipple(ripples, Vec2{9.0F}, faint);
    CHECK(ripples[2].at.x == 9.0F);
    CHECK(ripples[2].age == 0.0F);
}

TEST_CASE("Lantern Rush: an EPIC card's ring starts in the middle and dies out", "[lantern_rush][lens]") {
    CHECK(lantern::arrivalRing(-1.0F).strength == 0.0F);
    const auto early = lantern::arrivalRing(0.05F);
    const auto late = lantern::arrivalRing(0.4F);
    CHECK(early.center.x == Approx(0.5F));
    CHECK(late.radius > early.radius);
    CHECK(late.strength < early.strength);
    CHECK(lantern::arrivalRing(balance::kArrivalRingSeconds).strength == 0.0F);
}

TEST_CASE("Lantern Rush: the world lands in the picture's UVs", "[lantern_rush][lens]") {
    const Vec2 camera{10.0F, 20.0F};
    const Vec2 half{12.0F, 6.75F};
    CHECK(lantern::pictureUv(camera, camera, half).x == Approx(0.5F));
    CHECK(lantern::pictureUv(camera, camera, half).y == Approx(0.5F));
    // Up in the world is up in the picture, whose y runs downward.
    const Vec2 topLeft = lantern::pictureUv(camera + Vec2{-half.x, half.y}, camera, half);
    CHECK(topLeft.x == Approx(0.0F).margin(1e-5));
    CHECK(topLeft.y == Approx(0.0F).margin(1e-5));
}

TEST_CASE("Lantern Rush: few fires shimmer, the strongest and nearest, none on another",
          "[lantern_rush][lens]") {
    const std::vector<lantern::Heat> fires{{.at = {8.0F, 0.0F}, .reach = 1.0F, .push = 1.5F},
                                           {.at = {1.0F, 0.0F}, .reach = 1.0F, .push = 1.5F},
                                           {.at = {1.2F, 0.0F}, .reach = 1.0F, .push = 1.5F},
                                           {.at = {5.0F, 0.0F}, .reach = 1.0F, .push = 2.5F},
                                           {.at = {3.0F, 0.0F}, .reach = 1.0F, .push = 1.5F}};
    lantern::Hazes picked{};
    REQUIRE(lantern::pickHeat(fires, Vec2{0.0F}, picked) == 3);
    CHECK(picked[0].at.x == Approx(5.0F));
    CHECK(picked[1].at.x == Approx(1.0F));
    // The one at 1.2 lies within the one at 1.0.
    CHECK(picked[2].at.x == Approx(3.0F));
    CHECK(lantern::pickHeat({}, Vec2{0.0F}, picked) == 0);
}

TEST_CASE("Lantern Rush: the lens moves the picture by art pixels", "[lantern_rush][lens]") {
    CHECK(lantern::artPixelStep(720, 64.0F) == 1);
    CHECK(lantern::artPixelStep(1080, 64.0F) == 1);
    CHECK(lantern::artPixelStep(1440, 64.0F) == 2);
    CHECK(lantern::artPixelStep(2160, 64.0F) == 3);
    CHECK(lantern::artPixelStep(0, 64.0F) == 1);
}
