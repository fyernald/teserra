// The weather's rules (weather.hpp): which one comes, how it rolls in and clears.

#include "weather.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using lantern::Sky;
using lantern::Weather;
namespace balance = lantern::balance;

TEST_CASE("Lantern Rush: the same weather never comes twice in a row", "[lantern_rush][weather]") {
    for (const Weather last : {Weather::Clear, Weather::Night, Weather::Rain, Weather::Wind}) {
        for (const float roll : {0.0F, 0.3F, 0.5F, 0.7F, 0.999F, 1.0F}) {
            const Weather next = lantern::nextWeather(last, roll);
            CHECK(next != last);
            CHECK(next != Weather::Clear);
        }
    }
    // Every one of the three can come first.
    CHECK(lantern::nextWeather(Weather::Clear, 0.0F) == Weather::Night);
    CHECK(lantern::nextWeather(Weather::Clear, 0.5F) == Weather::Rain);
    CHECK(lantern::nextWeather(Weather::Clear, 0.9F) == Weather::Wind);
}

TEST_CASE("Lantern Rush: weather rolls in, holds and clears", "[lantern_rush][weather]") {
    Sky sky;
    sky.tick(1.0F, true);
    CHECK(sky.now == Weather::Clear);
    sky.start(Weather::Rain, 20.0F);
    CHECK(sky.shade == 0.0F);
    sky.tick(balance::kWeatherFadeSeconds * 0.5F, false);
    CHECK(sky.shade == Approx(0.5F));
    sky.tick(balance::kWeatherFadeSeconds, false);
    CHECK(sky.shade == 1.0F);
    CHECK(sky.is(Weather::Rain));
    // The chief falls: it clears soon, thinning out.
    sky.tick(0.1F, true);
    CHECK(sky.left == Approx(balance::kWeatherTailSeconds - 0.1F));
    sky.tick(balance::kWeatherTailSeconds - 0.1F - (balance::kWeatherFadeSeconds * 0.5F), true);
    CHECK(sky.shade == Approx(0.5F).margin(0.01F));
    sky.tick(balance::kWeatherFadeSeconds, true);
    CHECK(sky.now == Weather::Clear);
    CHECK(sky.shade == 0.0F);
}

TEST_CASE("Lantern Rush: the look moves from a clear day to the weather as it rolls in",
          "[lantern_rush][weather]") {
    const lantern::SkyLook clear = lantern::lookUnder(Weather::Clear, 0.0F);
    // A weather that has not rolled in yet looks like the clear day, not like an ungraded picture.
    for (const Weather each : {Weather::Night, Weather::Rain, Weather::Wind}) {
        const lantern::SkyLook none = lantern::lookUnder(each, 0.0F);
        CHECK(none.saturation == Approx(clear.saturation));
        CHECK(none.contrast == Approx(clear.contrast));
        CHECK(none.tint.b == Approx(clear.tint.b));
        CHECK(none.fog == Approx(clear.fog));
    }
    const lantern::SkyLook rain = lantern::lookUnder(Weather::Rain, 1.0F);
    CHECK(rain.saturation == Approx(lantern::kLooks[static_cast<unsigned>(Weather::Rain)].saturation));
    CHECK(rain.fog > clear.fog);
    CHECK(lantern::lookUnder(Weather::Rain, 0.5F).fog == Approx((clear.fog + rain.fog) * 0.5F));
}

TEST_CASE("Lantern Rush: farther reach widens the lantern", "[lantern_rush][weather]") {
    CHECK(lantern::lanternRadius(1.0F) == Approx(balance::kLanternRadius));
    CHECK(lantern::lanternRadius(3.0F) == Approx(balance::kLanternRadius + (2.0F * balance::kLanternGrowth)));
    CHECK(lantern::lanternRadius(0.5F) == Approx(balance::kLanternRadius));
}

TEST_CASE("Lantern Rush: a gale bends the plants downwind and the clouds' shadows go with the weather",
          "[lantern_rush][weather]") {
    CHECK(lantern::swayUnder(Weather::Clear, 0.0F).gale == 0.0F);
    CHECK(lantern::swayUnder(Weather::Clear, 0.0F).calm > 0.0F);
    CHECK(lantern::swayUnder(Weather::Rain, 1.0F).calm > lantern::swayUnder(Weather::Rain, 0.0F).calm);
    CHECK(lantern::swayUnder(Weather::Wind, 1.0F).gale > lantern::swayUnder(Weather::Wind, 0.5F).gale);
    // A plant never bends further than its quad has room for.
    const lantern::Sway worst = lantern::swayUnder(Weather::Wind, 1.0F);
    CHECK(worst.calm + worst.gale <= 6.0F);

    CHECK(lantern::cloudsUnder(0.0F) > 0.0F);
    CHECK(lantern::cloudsUnder(1.0F) == 0.0F);
    CHECK(lantern::cloudsUnder(0.5F) == Approx(lantern::cloudsUnder(0.0F) * 0.5F));
}
