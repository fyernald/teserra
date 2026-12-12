#include "common/window_mode.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace teserra;
using namespace teserra::platform;

namespace {

// Two 1920 x 1080 monitors side by side, the primary on the left.
constexpr std::array<ScreenRect, 2> kTwoMonitors{
    ScreenRect{.position = {0, 0}, .size = {1920U, 1080U}},
    ScreenRect{.position = {1920, 0}, .size = {1920U, 1080U}},
};

} // namespace

TEST_CASE("monitorWithLargestOverlap: a window mostly on one monitor belongs to it", "[platform][window]") {
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {100, 100}, .size = {1280U, 720U}}) == 0);
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {2100, 100}, .size = {1280U, 720U}}) == 1);
    // 400 pixels on the first monitor, 880 on the second.
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {1520, 100}, .size = {1280U, 720U}}) == 1);
}

TEST_CASE("monitorWithLargestOverlap: an equal overlap goes to the lower index", "[platform][window]") {
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {1280, 0}, .size = {1280U, 720U}}) == 0);
}

TEST_CASE("monitorWithLargestOverlap: a window off every screen takes the nearest monitor",
          "[platform][window]") {
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {5000, 100}, .size = {400U, 300U}}) == 1);
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {-3000, 100}, .size = {400U, 300U}}) == 0);
    CHECK(monitorWithLargestOverlap(kTwoMonitors, {.position = {100, 4000}, .size = {400U, 300U}}) == 0);
}

TEST_CASE("monitorWithLargestOverlap: works with monitors at negative positions", "[platform][window]") {
    const std::array<ScreenRect, 2> monitors{
        ScreenRect{.position = {0, 0}, .size = {1920U, 1080U}},
        ScreenRect{.position = {-1280, 200}, .size = {1280U, 720U}},
    };

    CHECK(monitorWithLargestOverlap(monitors, {.position = {-1000, 300}, .size = {600U, 400U}}) == 1);
}

TEST_CASE("closestVideoMode: an available mode is returned as it is", "[platform][window]") {
    const std::array<VideoMode, 3> modes{
        VideoMode{.size = {1280U, 720U}, .refreshRate = 60},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 60},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 144},
    };

    CHECK(closestVideoMode(modes, {.size = {1920U, 1080U}, .refreshRate = 144}) == modes[2]);
    CHECK(closestVideoMode(modes, {.size = {1280U, 720U}, .refreshRate = 60}) == modes[0]);
}

TEST_CASE("closestVideoMode: the size counts before the refresh rate", "[platform][window]") {
    const std::array<VideoMode, 3> modes{
        VideoMode{.size = {1280U, 720U}, .refreshRate = 144},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 60},
        VideoMode{.size = {2560U, 1440U}, .refreshRate = 60},
    };

    // 1700 x 960 is nearer 1920 x 1080 than 1280 x 720 (width + height: 340 against 660), although the
    // smaller mode has the wanted refresh rate.
    CHECK(closestVideoMode(modes, {.size = {1700U, 960U}, .refreshRate = 144}) == modes[1]);
}

TEST_CASE("closestVideoMode: a wanted rate of 0 takes the fastest mode of the nearest size",
          "[platform][window]") {
    const std::array<VideoMode, 3> modes{
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 60},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 165},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 120},
    };

    CHECK(closestVideoMode(modes, {.size = {1920U, 1080U}, .refreshRate = 0}) == modes[1]);
}

TEST_CASE("closestVideoMode: with an unavailable rate it takes the nearest rate", "[platform][window]") {
    const std::array<VideoMode, 3> modes{
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 60},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 120},
        VideoMode{.size = {1920U, 1080U}, .refreshRate = 165},
    };

    CHECK(closestVideoMode(modes, {.size = {1920U, 1080U}, .refreshRate = 100}) == modes[1]);
}

TEST_CASE("closestVideoMode: no modes give nothing", "[platform][window]") {
    CHECK_FALSE(closestVideoMode({}, {.size = {1920U, 1080U}, .refreshRate = 60}).has_value());
}
