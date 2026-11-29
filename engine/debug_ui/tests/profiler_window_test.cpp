// The Profiler window (#370): zones grouped by name and sorted, GPU rows after CPU rows, and the window
// draws, following the newest frame until one is picked.

#include <teserra/debug_ui/profiler_window.hpp>

#include <teserra/core/profiler.hpp>
#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;

namespace {

// A profiler history of one frame with known zones: "update" twice (3 ms and 1 ms), "render" once (2 ms), and
// a GPU zone "sprites" (5 ms).
struct OneFrame {
    OneFrame() {
        profiler.setRecording(true);
        profiler.setPaused(false);
        profiler.configure({.historyFrames = 4});
        Profiler::ThreadState* const state = profiler.beginZone();
        const u64 start = Profiler::now() - 10'000'000;
        profiler.endZone(*state, profiler.intern("update"), start); // ends now: about 10 ms
        static_cast<void>(profiler.beginZone());
        profiler.endZone(*state, profiler.intern("render"), Profiler::now() - 2'000'000);
        static_cast<void>(profiler.beginZone());
        profiler.endZone(*state, profiler.intern("update"), Profiler::now() - 1'000'000);
        profiler.endFrame();
        ProfileFrame& frame = *profiler.frameByIndex(0);
        frame.gpuZones.push_back(ProfileZone{.startNs = frame.startNs,
                                             .endNs = frame.startNs + 5'000'000,
                                             .name = profiler.intern("sprites"),
                                             .thread = Profiler::kGpuThread});
    }
    ~OneFrame() { profiler.configure({}); }
    OneFrame(const OneFrame&) = delete;
    OneFrame& operator=(const OneFrame&) = delete;
    OneFrame(OneFrame&&) = delete;
    OneFrame& operator=(OneFrame&&) = delete;

    Profiler& profiler = Profiler::instance();
};

std::vector<std::string_view> rowNames(const Profiler& profiler, const std::vector<ZoneStats>& rows) {
    std::vector<std::string_view> names;
    names.reserve(rows.size());
    for (const ZoneStats& row : rows) {
        names.push_back(profiler.name(row.name));
    }
    return names;
}

} // namespace

TEST_CASE("aggregateZones: zones grouped by name, sorted, GPU rows last", "[debug_ui][profiler]") {
    const OneFrame fixture;
    const Profiler& profiler = fixture.profiler;
    const ProfileFrame& frame = *profiler.frame(0);
    std::vector<ZoneStats> rows;
    std::vector<u32> slots;

    aggregateZones(profiler, frame, ZoneSort::Total, rows, slots);
    REQUIRE(rows.size() == 3);
    CHECK(rowNames(profiler, rows) == std::vector<std::string_view>{"update", "render", "sprites"});
    CHECK(rows[0].calls == 2);
    CHECK(rows[0].maxNs >= 9'000'000);
    CHECK(rows[0].totalNs >= rows[0].maxNs);
    CHECK_FALSE(rows[1].gpu);
    CHECK(rows[2].gpu);
    CHECK(rows[2].totalNs == 5'000'000);

    aggregateZones(profiler, frame, ZoneSort::Name, rows, slots);
    CHECK(rowNames(profiler, rows) == std::vector<std::string_view>{"render", "update", "sprites"});
    aggregateZones(profiler, frame, ZoneSort::Calls, rows, slots);
    CHECK(rowNames(profiler, rows).front() == "update");
}

TEST_CASE("ProfilerWindow: draws the newest frame until one is picked", "[debug_ui][profiler]") {
    const OneFrame fixture;
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    ProfilerWindow window;
    debugUi->addWindow("Profiler", [&] { window.draw(fixture.profiler); });
    for (int frame = 0; frame < 2; ++frame) {
        debugUi->beginFrame({1000.0F, 700.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
    CHECK_FALSE(window.selectedFrame().has_value());
}

TEST_CASE("ProfilerWindow: draws without frames", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    profiler.configure({.historyFrames = 4});
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    ProfilerWindow window;
    debugUi->addWindow("Profiler", [&] { window.draw(profiler); });
    debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
    debugUi->drawWindows();
    debugUi->endFrame();
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
    profiler.configure({});
}
