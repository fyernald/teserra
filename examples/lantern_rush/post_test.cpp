// The post-processing's rules (post.hpp): how much glows, and which vignette a frame gets.

#include "post.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
namespace balance = lantern::balance;

TEST_CASE("Lantern Rush: only the brightest things glow until something blazes", "[lantern_rush][post]") {
    const lantern::Glow calm = lantern::glowOf(0.0F, 0.0F);
    CHECK(calm.threshold == Approx(balance::kBloomThreshold));
    CHECK(calm.intensity == Approx(balance::kBloomIntensity));

    const lantern::Glow arrival = lantern::glowOf(1.0F, 0.0F);
    CHECK(arrival.threshold == Approx(balance::kBlazeThreshold));
    CHECK(arrival.intensity > calm.intensity);
    CHECK(arrival.intensity <= 1.0F);

    // A blaze fading out comes back to the calm look without a jump.
    const lantern::Glow fading = lantern::glowOf(0.001F, 0.0F);
    CHECK(fading.threshold == Approx(calm.threshold).margin(0.01));
    CHECK(fading.intensity == Approx(calm.intensity).margin(0.01));
}

TEST_CASE("Lantern Rush: the strongest shade colors the one vignette", "[lantern_rush][post]") {
    const teserra::Color red{.r = 0.4F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    const teserra::Color gold{.r = 0.4F, .g = 0.2F, .b = 0.0F, .a = 1.0F};

    const lantern::Shade calm = lantern::vignetteOf({{0.0F, red}});
    CHECK(calm.strength == Approx(balance::kVignette));
    CHECK(calm.color.r == Approx(balance::kVignetteColor.r));

    const lantern::Shade strong = lantern::vignetteOf({{0.34F, red}, {0.6F, gold}, {0.1F, red}});
    CHECK(strong.strength == Approx(0.6F));
    CHECK(strong.color.g == Approx(gold.g));

    // A faint one tints the base only a little: nothing snaps when it grows or fades.
    const lantern::Shade faint = lantern::vignetteOf({{0.03F, red}});
    CHECK(faint.strength == Approx(balance::kVignette));
    CHECK(faint.color.r < 0.1F);
}

TEST_CASE("Lantern Rush: the corners close in as health drops", "[lantern_rush][post]") {
    CHECK(lantern::woundOf(1.0F) == 0.0F);
    CHECK(lantern::woundOf(balance::kWounded) == 0.0F);
    CHECK(lantern::woundOf(0.0F) == Approx(1.0F));
    CHECK(lantern::woundShade(0.0F).strength == 0.0F);
    CHECK(lantern::woundShade(1.0F).strength == Approx(balance::kWoundedVignette));
    CHECK(lantern::woundShade(0.5F).strength > balance::kVignette);
    CHECK(lantern::vignetteStart(0.0F) == Approx(balance::kVignetteStart));
    CHECK(lantern::vignetteStart(1.0F) < lantern::vignetteStart(0.5F));
}
