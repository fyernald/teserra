// The engine profiler (#369): zones with their nesting on several threads, frames in a ring, pause, recording
// off, dynamic names that outlive their strings, thread names, and no allocation once warmed up.

#include <teserra/core/profiler.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace teserra;

namespace {

// Each test starts from an empty history of 8 frames, recording and not paused.
struct ProfilerFixture {
    ProfilerFixture() {
        profiler.setRecording(true);
        profiler.setPaused(false);
        profiler.configure({.historyFrames = 8});
    }
    ~ProfilerFixture() {
        profiler.setPaused(false);
        profiler.setRecording(true);
        profiler.configure({});
    }
    ProfilerFixture(const ProfilerFixture&) = delete;
    ProfilerFixture& operator=(const ProfilerFixture&) = delete;
    ProfilerFixture(ProfilerFixture&&) = delete;
    ProfilerFixture& operator=(ProfilerFixture&&) = delete;

    Profiler& profiler = Profiler::instance();
};

std::vector<std::string_view> names(const Profiler& profiler, const ProfileFrame& frame) {
    std::vector<std::string_view> result;
    for (const ProfileZone& zone : profiler.zones(frame)) {
        result.push_back(profiler.name(zone.name));
    }
    return result;
}

void outerAndInner() {
    TESERRA_PROFILE_SCOPE("outer");
    {
        TESERRA_PROFILE_SCOPE("inner");
    }
}

} // namespace

#if TESERRA_WITH_PROFILER
TEST_CASE("Profiler: zones end up in the frame they ended in, with their depth", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    outerAndInner();
    profiler.endFrame();

    REQUIRE(profiler.frameCount() == 1);
    const ProfileFrame& frame = *profiler.frame(0);
    const std::span<const ProfileZone> zones = profiler.zones(frame);
    REQUIRE(zones.size() == 2);
    CHECK(names(profiler, frame) == std::vector<std::string_view>{"inner", "outer"}); // in ending order
    CHECK(zones[0].depth == 1);
    CHECK(zones[1].depth == 0);
    CHECK(zones[1].startNs <= zones[0].startNs);
    CHECK(zones[0].endNs <= zones[1].endNs);
    CHECK(frame.startNs <= zones[1].startNs);
    CHECK(zones[1].endNs <= frame.endNs);
    CHECK(frame.index == 0);
}

TEST_CASE("Profiler: the ring keeps the newest frames", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    for (int i = 0; i < 20; ++i) {
        outerAndInner();
        profiler.endFrame();
    }
    CHECK(profiler.frameCount() == 8);
    CHECK(profiler.frame(0)->index == 19);
    CHECK(profiler.frame(7)->index == 12);
    CHECK(profiler.frame(8) == nullptr);
    CHECK(profiler.frameByIndex(15) == profiler.frame(4));
    CHECK(profiler.frameByIndex(3) == nullptr);
    CHECK(profiler.currentFrameIndex() == 20);
}

TEST_CASE("Profiler: zones of other threads, with their thread names", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    profiler.setThreadName("Test main");
    std::thread worker([] {
        TESERRA_PROFILE_THREAD_NAME("Test worker");
        outerAndInner();
    });
    worker.join();
    outerAndInner();
    profiler.endFrame();

    const std::span<const ProfileZone> zones = profiler.zones(*profiler.frame(0));
    REQUIRE(zones.size() == 4);
    std::vector<std::string> threads;
    for (const ProfileZone& zone : zones) {
        threads.push_back(profiler.threadName(zone.thread));
    }
    CHECK(std::ranges::count(threads, "Test main") == 2);
    CHECK(std::ranges::count(threads, "Test worker") == 2);
    CHECK(profiler.threadName(Profiler::kGpuThread) == "GPU");
}

TEST_CASE("Profiler: a dynamic name outlives its string", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    {
        std::string system = "move_player";
        TESERRA_PROFILE_SCOPE_DYNAMIC(system);
        system = "something else"; // same buffer, other text: the zone keeps the name it started with
    }
    {
        const std::string other = "collect_coins";
        TESERRA_PROFILE_SCOPE_DYNAMIC(other);
    }
    profiler.endFrame();
    CHECK(names(profiler, *profiler.frame(0)) ==
          std::vector<std::string_view>{"move_player", "collect_coins"});
}

TEST_CASE("Profiler: paused keeps the history; recording off records nothing", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    outerAndInner();
    profiler.endFrame();

    profiler.setPaused(true);
    outerAndInner();
    profiler.endFrame();
    CHECK(profiler.frameCount() == 1);
    profiler.setPaused(false);
    profiler.endFrame(); // the zones recorded while paused were dropped
    CHECK(profiler.zones(*profiler.frame(0)).empty());

    profiler.setRecording(false);
    outerAndInner();
    profiler.endFrame();
    CHECK(profiler.zones(*profiler.frame(0)).empty());
}

TEST_CASE("Profiler: busy frames push the oldest out of the zone ring", "[core][profiler]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    profiler.configure({.historyFrames = 8, .zoneCapacity = 10, .threadZoneCapacity = 8});
    for (int i = 0; i < 3; ++i) {
        outerAndInner(); // 4 zones per frame
        outerAndInner();
        profiler.endFrame();
    }
    // In a ring of 10, the frames' zones are at 0..3, 4..7 and, so as not to wrap, 10..13: on top of 0..3.
    CHECK(profiler.frameCount() == 2);
    CHECK(profiler.frame(1)->index == 1);
    CHECK(profiler.zones(*profiler.frame(0)).size() == 4);

    for (int i = 0; i < 6; ++i) {
        outerAndInner(); // 12 zones on one thread in one frame: 8 kept, 4 dropped
    }
    profiler.endFrame();
    CHECK(profiler.zones(*profiler.frame(0)).size() == 8);
    CHECK(profiler.droppedZones() == 4);
}

TEST_CASE("Profiler: recording and ending frames allocate nothing once warmed up",
          "[core][profiler][allocation]") {
    const ProfilerFixture fixture;
    Profiler& profiler = fixture.profiler;
    {
        const test::AllocationCounter firstSight;
        static_cast<void>(profiler.intern("a name never seen before"));
        CHECK(firstSight.count() == 0); // interning a new name copies into preallocated storage
    }
    const std::string dynamic = "system";
    const auto frame = [&] {
        for (int i = 0; i < 50; ++i) {
            outerAndInner();
            TESERRA_PROFILE_SCOPE_DYNAMIC(dynamic);
        }
        profiler.endFrame();
    };
    frame(); // the thread's buffer and the dynamic name

    const test::AllocationCounter allocations;
    frame();
    frame();
    CHECK(allocations.count() == 0);
}
#endif

TEST_CASE("Profiler: interned names are shared and stable", "[core][profiler]") {
    Profiler& profiler = Profiler::instance();
    const u32 first = profiler.intern("profiler test name");
    CHECK(profiler.intern(std::string("profiler test name")) == first); // by content
    CHECK(profiler.internLiteral("profiler test name") == first);
    CHECK(profiler.name(first) == "profiler test name");
    CHECK(profiler.name(0xFFFFFFFFU).empty());
    CHECK(profiler.intern("") == 0);
}
