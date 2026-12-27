// A frame of the engine profiler in a few named parts (#1030): the self time of the main thread's zones by
// group, largest first, adding up to the frame's time.

#include <teserra/core/profile_summary.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/core/profiler.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>
#include <thread>
#include <vector>

using namespace teserra;

namespace {

// The time of the share named `name`, 0 without one.
u64 timeOf(const std::vector<ProfileShare>& shares, std::string_view name) {
    const auto found = std::ranges::find(shares, name, &ProfileShare::name);
    return found != shares.end() ? found->ns : 0;
}

u64 sum(const std::vector<ProfileShare>& shares) {
    u64 total = 0;
    for (const ProfileShare& share : shares) {
        total += share.ns;
    }
    return total;
}

void wait(int milliseconds) {
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

} // namespace

TEST_CASE("profileZoneMatches: a name as it is, or the beginning of names before a star",
          "[core][profiler]") {
    CHECK(profileZoneMatches("Lights", "Lights"));
    CHECK_FALSE(profileZoneMatches("Lights", "Lights of the town"));
    CHECK(profileZoneMatches("teserra.physics*", "teserra.physics_debug"));
    CHECK_FALSE(profileZoneMatches("teserra.physics*", "teserra.particles"));
    CHECK(profileZoneMatches("*", "game.walk"));
    CHECK_FALSE(profileZoneMatches("", "game.walk"));
}

TEST_CASE("defaultProfileGroups: every part has zones, and the game takes what the engine does not",
          "[core][profiler]") {
    const std::span<const ProfileGroup> groups = defaultProfileGroups();
    REQUIRE_FALSE(groups.empty());
    for (const ProfileGroup& group : groups) {
        CHECK_FALSE(group.name.empty());
        CHECK_FALSE(group.zones.empty());
    }
    CHECK(groups.back().name == "Game");
    CHECK(groups.back().zones.front() == "*");
}

#if TESERRA_WITH_PROFILER
TEST_CASE(
    "summarizeFrame: the self time of the main thread's zones by group, largest first, adding up to the "
    "frame",
    "[core][profiler]") {
    Profiler& profiler = Profiler::instance();
    profiler.setRecording(true);
    profiler.setPaused(false);
    profiler.configure({.historyFrames = 4});
    profiler.endFrame(); // the frame starts now

    {
        TESERRA_PROFILE_SCOPE("Update");
        {
            TESERRA_PROFILE_SCOPE("game.walk");
            wait(12);
        }
        {
            TESERRA_PROFILE_SCOPE("teserra.physics");
            wait(3);
        }
    }
    {
        TESERRA_PROFILE_SCOPE("Lights");
        wait(1);
    }
    // Another thread's zones are not the main thread's time.
    std::thread([] {
        TESERRA_PROFILE_SCOPE("game.walk");
        wait(4);
    }).join();
    wait(1); // outside every zone
    profiler.endFrame();

    const ProfileFrame* frame = profiler.frame(0);
    REQUIRE(frame != nullptr);
    std::vector<ProfileShare> shares;
    summarizeFrame(profiler, *frame, defaultProfileGroups(), shares);
    INFO(frame->durationNs());
    CHECK(sum(shares) == frame->durationNs());
    REQUIRE(shares.size() >= 4);
    // The game's system, and not the other thread's zone of the same name. Sleeps can last longer than asked
    // (a whole tick of 15 ms on some systems), so only the least time is checked.
    CHECK(timeOf(shares, "Game") >= 12'000'000U);
    CHECK(timeOf(shares, "Physics") >= 3'000'000U);
    CHECK(timeOf(shares, "Lights") >= 1'000'000U);
    CHECK(timeOf(shares, kProfileUnmeasuredName) >= 5'000'000U); // the other thread and the last wait
    // The phase spent almost nothing itself: its time is its systems'.
    CHECK(timeOf(shares, "Engine") < timeOf(shares, "Physics"));
    CHECK(std::ranges::is_sorted(shares,
                                 [](const ProfileShare& a, const ProfileShare& b) { return a.ns > b.ns; }));
    CHECK(std::ranges::none_of(shares, [](const ProfileShare& share) { return share.ns == 0; }));

    // Without a group that takes every zone, the rest is Other.
    constexpr std::array<std::string_view, 1> kPhysics{"teserra.physics*"};
    const std::array groups{ProfileGroup{.name = "Physics", .zones = kPhysics}};
    summarizeFrame(profiler, *frame, groups, shares);
    CHECK(sum(shares) == frame->durationNs());
    CHECK(timeOf(shares, kProfileOtherName) >= 13'000'000U);

    profiler.configure({});
}

TEST_CASE("summarizeGpuFrame: the GPU's passes by name, largest first", "[core][profiler]") {
    Profiler& profiler = Profiler::instance();
    profiler.configure({.historyFrames = 4});
    profiler.endFrame();
    ProfileFrame* frame = profiler.frameByIndex(profiler.frame(0)->index);
    REQUIRE(frame != nullptr);
    const u32 sprites = profiler.intern("Sprites");
    const u32 ui = profiler.intern("UI");
    const u32 inner = profiler.intern("Lights");
    frame->gpuZones = {
        {.startNs = 0, .endNs = 100, .name = ui, .thread = Profiler::kGpuThread},
        {.startNs = 100, .endNs = 400, .name = sprites, .thread = Profiler::kGpuThread},
        {.startNs = 120, .endNs = 200, .name = inner, .depth = 1, .thread = Profiler::kGpuThread},
        {.startNs = 400, .endNs = 450, .name = ui, .thread = Profiler::kGpuThread},
    };
    std::vector<ProfileShare> shares;
    summarizeGpuFrame(profiler, *frame, shares);
    REQUIRE(shares.size() == 2);
    CHECK(shares[0].name == "Sprites");
    CHECK(shares[0].ns == 300);
    CHECK(shares[1].name == "UI");
    CHECK(shares[1].ns == 150);
    profiler.configure({});
}
#endif
