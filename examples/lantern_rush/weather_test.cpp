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
