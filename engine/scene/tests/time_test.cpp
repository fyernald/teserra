// Scene time (#429): the time scale and hit-stop change game time only, and a hit-stop ends by itself.

#include <teserra/scene/time.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using Catch::Approx;

TEST_CASE("Time: scale 0 stops game time while real time runs", "[scene][time]") {
    scene::Time time;
    time.advance(0.25F, 0.02F);
    CHECK(time.deltaSeconds() == Approx(0.25F));
    CHECK(time.unscaledDeltaSeconds() == Approx(0.25F));
    time.setTimeScale(0.0F);
    time.advance(0.25F, 0.02F);
    CHECK(time.deltaSeconds() == 0.0F);
    CHECK(time.unscaledDeltaSeconds() == Approx(0.25F));
    CHECK(time.elapsedSeconds() == Approx(0.25));
    time.setTimeScale(0.5F);
    time.advance(0.5F, 0.02F);
    CHECK(time.deltaSeconds() == Approx(0.25F));
    time.setTimeScale(-3.0F);
    CHECK(time.timeScale() == 0.0F);
}

TEST_CASE("Time: a hit-stop freezes game time and ends by itself", "[scene][time]") {
    scene::Time time;
    time.hitStop(0.125F);
    time.hitStop(0.0625F); // the longer one holds
    CHECK(time.hitStopSeconds() == Approx(0.125F));
    time.advance(0.0625F, 0.02F);
    CHECK(time.deltaSeconds() == 0.0F);
    CHECK(time.unscaledDeltaSeconds() == Approx(0.0625F));
    time.advance(0.25F, 0.02F); // the rest of the stop, then game time
    CHECK(time.deltaSeconds() == Approx(0.1875F));
    CHECK(time.hitStopSeconds() == 0.0F);
    time.advance(0.25F, 0.02F);
    CHECK(time.deltaSeconds() == Approx(0.25F));
}
