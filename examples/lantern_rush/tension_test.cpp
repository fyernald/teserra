// The tension of a Goblin Chief's fight (#512): the heartbeat, the music and the vignette's pulse.

#include "tension.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: the heartbeat quickens as the chief's health falls", "[lantern_rush][tension]") {
    CHECK(heartbeatBpm(1.0F) == Catch::Approx(balance::kHeartbeatSlow));
    CHECK(heartbeatBpm(0.0F) == Catch::Approx(balance::kHeartbeatFast));
    float last = heartbeatBpm(1.0F);
    for (int step = 1; step <= 100; ++step) {
        const float share = 1.0F - (static_cast<float>(step) / 100.0F);
        CHECK(heartbeatBpm(share) >= last);
        last = heartbeatBpm(share);
    }
    // A health out of range is held to it.
    CHECK(heartbeatBpm(2.0F) == Catch::Approx(balance::kHeartbeatSlow));
    CHECK(heartbeatBpm(-1.0F) == Catch::Approx(balance::kHeartbeatFast));
    CHECK(heartbeatSeconds(1.0F) == Catch::Approx(60.0F / balance::kHeartbeatSlow));
    CHECK(heartbeatSeconds(0.0F) < heartbeatSeconds(1.0F));
}

TEST_CASE("Lantern Rush: no flash is faster than three a second", "[lantern_rush][tension]") {
    // One flash to a beat, and the quickest beat is below the limit.
    CHECK(balance::kHeartbeatFast / 60.0F <= balance::kMostFlashesPerSecond);
    CHECK(1.0F / heartbeatSeconds(0.0F) <= balance::kMostFlashesPerSecond);
    // A flash lasts for most of a beat: it has faded to a fifth well within the quickest one.
    const float quickest = heartbeatSeconds(0.0F);
    CHECK(tensionVignette(1.0F, quickest) < 0.3F * balance::kTensionVignette);
    // And the chief's steps are not flashes of the picture.
    CHECK(1.0F / balance::kChiefStepSeconds <= balance::kMostFlashesPerSecond);
}

TEST_CASE("Lantern Rush: the tension rises with a chief and dies down without one",
          "[lantern_rush][tension]") {
    float tension = 0.0F;
    // From nothing to the whole in a couple of seconds, and held there.
    for (int step = 0; step < 100; ++step) {
        const float before = tension;
        tension = tensionStep(tension, true, 1.0F / 60.0F);
        CHECK(tension >= before);
        CHECK(tension - before < 0.02F);
    }
    CHECK(tension == 1.0F);
    // And back to nothing once the chief is gone, never below it.
    for (int step = 0; step < 120; ++step) {
        const float before = tension;
        tension = tensionStep(tension, false, 1.0F / 60.0F);
        CHECK(tension <= before);
    }
    CHECK(tension == 0.0F);
    // Nothing is left of it: the music is at its own pitch again and the pulse is gone.
    CHECK(musicPitch(tension) == 1.0F);
    CHECK(tensionVignette(tension, 0.0F) == 0.0F);
    CHECK(tensionVignette(tension, 0.1F) == 0.0F);
}

TEST_CASE("Lantern Rush: the music runs a little faster under tension", "[lantern_rush][tension]") {
    CHECK(musicPitch(0.0F) == 1.0F);
    CHECK(musicPitch(1.0F) == Catch::Approx(1.0F + balance::kMusicFaster));
    CHECK(musicPitch(0.5F) > 1.0F);
    CHECK(musicPitch(0.5F) < musicPitch(1.0F));
    CHECK(musicPitch(5.0F) == musicPitch(1.0F));
    CHECK(balance::kMusicFaster < 0.15F);
}

TEST_CASE("Lantern Rush: the vignette's pulse comes fast and fades over the beat",
          "[lantern_rush][tension]") {
    CHECK(tensionVignette(1.0F, -0.1F) == 0.0F);
    CHECK(tensionVignette(1.0F, 0.0F) == 0.0F);
    const float peak = tensionVignette(1.0F, 0.06F);
    CHECK(peak > 0.0F);
    CHECK(peak <= balance::kTensionVignette);
    CHECK(tensionVignette(1.0F, 0.3F) < peak);
    CHECK(tensionVignette(1.0F, 0.6F) < tensionVignette(1.0F, 0.3F));
    // Less tension, less pulse.
    CHECK(tensionVignette(0.5F, 0.06F) == Catch::Approx(0.5F * peak));
}
