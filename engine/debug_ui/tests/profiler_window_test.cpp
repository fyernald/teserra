// The Profiler window (#370): zones grouped by name and sorted, with their self time (#423), GPU rows after
// CPU rows, the frame time statistics of the history (#424), the CSV export (#426), the vsync wait (#425),
// and the window draws, following the newest frame until one is picked.

#include <teserra/debug_ui/profiler_window.hpp>

#include <teserra/core/profiler.hpp>
#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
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

// A history of one frame with nested zones: "frame" (about 10 ms) holds "update" (about 6 ms) and "render"
// (about 2 ms), and "render" holds "draw" twice (about 1 ms each).
struct NestedFrame {
    NestedFrame() {
        profiler.setRecording(true);
        profiler.setPaused(false);
        profiler.configure({.historyFrames = 4});
        Profiler::ThreadState* const frameState = profiler.beginZone(); // "frame"
        const u64 frameStart = Profiler::now() - 10'000'000;
        static_cast<void>(profiler.beginZone()); // "update"
        profiler.endZone(*frameState, profiler.intern("update"), Profiler::now() - 6'000'000);
        const u64 renderStart = Profiler::now() - 2'000'000;
        static_cast<void>(profiler.beginZone()); // "render"
        static_cast<void>(profiler.beginZone()); // "draw"
        profiler.endZone(*frameState, profiler.intern("draw"), Profiler::now() - 1'000'000);
        static_cast<void>(profiler.beginZone()); // "draw"
        profiler.endZone(*frameState, profiler.intern("draw"), Profiler::now() - 1'000'000);
        profiler.endZone(*frameState, profiler.intern("render"), renderStart);
        profiler.endZone(*frameState, profiler.intern("frame"), frameStart);
        profiler.endFrame();
    }
    ~NestedFrame() { profiler.configure({}); }
    NestedFrame(const NestedFrame&) = delete;
    NestedFrame& operator=(const NestedFrame&) = delete;
    NestedFrame(NestedFrame&&) = delete;
    NestedFrame& operator=(NestedFrame&&) = delete;

    Profiler& profiler = Profiler::instance();
};

// A history with one frame per entry of `durationsMs`, oldest first, each lasting that long.
void fillHistory(Profiler& profiler, const std::vector<u64>& durationsMs) {
    profiler.setRecording(true);
    profiler.setPaused(false);
    profiler.configure({.historyFrames = 256});
    for (usize frame = 0; frame < durationsMs.size(); ++frame) {
        profiler.endFrame();
        ProfileFrame& added = *profiler.frameByIndex(frame);
        added.endNs = added.startNs + (durationsMs[frame] * 1'000'000);
    }
}

// A new empty directory, removed with its files at the end of the test.
class TemporaryDirectory {
public:
    TemporaryDirectory()
        : m_path(std::filesystem::temp_directory_path() /
                 std::format("teserra_profiler_csv_test-{}",
                             std::chrono::steady_clock::now().time_since_epoch().count())) {
        std::filesystem::create_directories(m_path);
    }
    // Removing may allocate; running out of memory in a test ends the run anyway.
    ~TemporaryDirectory() { // NOLINT(bugprone-exception-escape)
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    TemporaryDirectory(TemporaryDirectory&&) = delete;
    TemporaryDirectory& operator=(TemporaryDirectory&&) = delete;

    [[nodiscard]] std::string file(std::string_view name) const {
        const std::u8string path = (m_path / std::filesystem::path(name)).generic_u8string();
        return {path.begin(), path.end()};
    }

private:
    std::filesystem::path m_path;
};

// A GPU zone of `durationNs` on `frame`, named `name`.
void addGpuZone(Profiler& profiler, ProfileFrame& frame, std::string_view name, u64 durationNs) {
    frame.gpuZones.push_back(ProfileZone{.startNs = frame.startNs,
                                         .endNs = frame.startNs + durationNs,
                                         .name = profiler.intern(name),
                                         .thread = Profiler::kGpuThread});
}

const ZoneStats* rowNamed(const Profiler& profiler, const std::vector<ZoneStats>& rows,
                          std::string_view name) {
    for (const ZoneStats& row : rows) {
        if (profiler.name(row.name) == name) {
            return &row;
        }
    }
    return nullptr;
}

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

TEST_CASE("vsyncWaitNs: the time of the vsync wait zones, and nothing without them", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    profiler.setRecording(true);
    profiler.setPaused(false);
    profiler.configure({.historyFrames = 4});
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    ProfilerWindow window;
    debugUi->addWindow("Profiler", [&] { window.draw(profiler); });
    const auto draw = [&] {
        debugUi->beginFrame({1000.0F, 700.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
        CHECK(debugUi->drawData()->TotalVtxCount > 0);
    };

    // A frame without vsync: "update" only.
    Profiler::ThreadState* const state = profiler.beginZone();
    profiler.endZone(*state, profiler.intern("update"), Profiler::now() - 3'000'000);
    profiler.endFrame();
    CHECK(vsyncWaitNs(profiler, *profiler.frame(0)) == 0);
    draw();

    // A frame with vsync: "present" holds a wait of about 12 ms, and the work around it is not counted.
    const u64 presentStart = Profiler::now() - 14'000'000;
    static_cast<void>(profiler.beginZone()); // "present"
    static_cast<void>(profiler.beginZone()); // the wait
    const u64 waitStart = Profiler::now() - 12'000'000;
    profiler.endZone(*state, profiler.intern(kVsyncWaitZoneName), waitStart);
    profiler.endZone(*state, profiler.intern("present"), presentStart);
    profiler.endFrame();
    const ProfileFrame& frame = *profiler.frame(0);
    const auto zones = profiler.zones(frame);
    const auto wait = std::ranges::find_if(
        zones, [&](const ProfileZone& zone) { return profiler.name(zone.name) == kVsyncWaitZoneName; });
    REQUIRE(wait != zones.end());
    CHECK(vsyncWaitNs(profiler, frame) == wait->durationNs());
    CHECK(vsyncWaitNs(profiler, frame) >= 12'000'000);
    CHECK(vsyncWaitNs(profiler, frame) < 14'000'000);
    draw();

    profiler.configure({});
}

TEST_CASE("aggregateZones: self time is the total minus the zones nested directly inside",
          "[debug_ui][profiler]") {
    const NestedFrame fixture;
    const Profiler& profiler = fixture.profiler;
    std::vector<ZoneStats> rows;
    std::vector<u32> slots;
    aggregateZones(profiler, *profiler.frame(0), ZoneSort::Total, rows, slots);

    const ZoneStats* const frame = rowNamed(profiler, rows, "frame");
    const ZoneStats* const update = rowNamed(profiler, rows, "update");
    const ZoneStats* const render = rowNamed(profiler, rows, "render");
    const ZoneStats* const draw = rowNamed(profiler, rows, "draw");
    REQUIRE((frame != nullptr && update != nullptr && render != nullptr && draw != nullptr));
    CHECK(draw->calls == 2);

    // A leaf's self time is its total.
    CHECK(update->selfNs == update->totalNs);
    CHECK(draw->selfNs == draw->totalNs);
    // A parent's self time plus its children's totals is its total, and only direct children count: "draw" is
    // inside "render", not "frame".
    CHECK(render->selfNs + draw->totalNs == render->totalNs);
    CHECK(frame->selfNs + update->totalNs + render->totalNs == frame->totalNs);
    CHECK(frame->selfNs < frame->totalNs);
}

TEST_CASE("aggregateZones: sorted by self time", "[debug_ui][profiler]") {
    const NestedFrame fixture;
    const Profiler& profiler = fixture.profiler;
    std::vector<ZoneStats> rows;
    std::vector<u32> slots;
    aggregateZones(profiler, *profiler.frame(0), ZoneSort::Self, rows, slots);
    REQUIRE(rows.size() == 4);
    for (usize row = 1; row < rows.size(); ++row) {
        CHECK(rows[row - 1].selfNs >= rows[row].selfNs);
    }
    // "frame" has the longest total but gives most of it to its children: "update" costs the most itself.
    CHECK(rowNames(profiler, rows).front() == "update");
    aggregateZones(profiler, *profiler.frame(0), ZoneSort::Total, rows, slots);
    CHECK(rowNames(profiler, rows).front() == "frame");
}

TEST_CASE("aggregateZones: GPU zones nest by depth and time", "[debug_ui][profiler]") {
    const OneFrame fixture;
    const Profiler& profiler = fixture.profiler;
    ProfileFrame& frame = *fixture.profiler.frameByIndex(0);
    const u64 start = frame.startNs;
    // Not in end order: a pass of 5 ms with two 1 ms and 2 ms passes inside, and one outside it.
    frame.gpuZones.clear();
    frame.gpuZones.push_back({.startNs = start + 1'000'000,
                              .endNs = start + 3'000'000,
                              .name = 1,
                              .depth = 1,
                              .thread = Profiler::kGpuThread});
    frame.gpuZones.push_back({.startNs = start,
                              .endNs = start + 5'000'000,
                              .name = 2,
                              .depth = 0,
                              .thread = Profiler::kGpuThread});
    frame.gpuZones.push_back({.startNs = start + 3'000'000,
                              .endNs = start + 4'000'000,
                              .name = 3,
                              .depth = 1,
                              .thread = Profiler::kGpuThread});
    frame.gpuZones.push_back({.startNs = start + 6'000'000,
                              .endNs = start + 7'000'000,
                              .name = 4,
                              .depth = 1,
                              .thread = Profiler::kGpuThread});

    std::vector<ZoneStats> rows;
    std::vector<u32> slots;
    aggregateZones(profiler, frame, ZoneSort::Name, rows, slots);
    u64 parentSelf = 0;
    for (const ZoneStats& row : rows) {
        if (row.gpu && row.name == 2) {
            parentSelf = row.selfNs;
        }
    }
    CHECK(parentSelf == 2'000'000);
}

TEST_CASE("frameStats: average, p99 and worst over the history", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    std::vector<u64> scratch;

    // No frames: all zero.
    profiler.configure({.historyFrames = 8});
    const FrameStats none = frameStats(profiler, scratch);
    CHECK(none.frames == 0);
    CHECK(none.averageNs == 0);
    CHECK(none.p99Ns == 0);
    CHECK(none.worstNs == 0);
    CHECK(none.averageFps() == 0.0);

    // One frame: every number is its time.
    fillHistory(profiler, {20});
    const FrameStats one = frameStats(profiler, scratch);
    CHECK(one.frames == 1);
    CHECK(one.averageNs == 20'000'000);
    CHECK(one.p99Ns == 20'000'000);
    CHECK(one.worstNs == 20'000'000);
    CHECK(std::abs(one.averageFps() - 50.0) < 1e-9);

    // 1 to 100 ms, newest first so the order is not sorted: the 99th of 100 frames is 99 ms.
    std::vector<u64> times;
    for (u64 ms = 100; ms >= 1; --ms) {
        times.push_back(ms);
    }
    fillHistory(profiler, times);
    const FrameStats hundred = frameStats(profiler, scratch);
    CHECK(hundred.frames == 100);
    CHECK(hundred.averageNs == 50'500'000);
    CHECK(hundred.p99Ns == 99'000'000);
    CHECK(hundred.worstNs == 100'000'000);
    CHECK(std::abs(hundred.averageFps() - (1000.0 / 50.5)) < 1e-9);

    profiler.configure({});
}

TEST_CASE("frameStats: a spike shows in p99 and worst but little in the average", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    std::vector<u64> times(199, 16);
    times.push_back(200); // one slow frame in 200
    fillHistory(profiler, times);
    std::vector<u64> scratch;
    const FrameStats stats = frameStats(profiler, scratch);
    CHECK(stats.frames == 200);
    CHECK(stats.worstNs == 200'000'000);
    // Nearest rank: the 198th of 200 frames, still a normal one; the spike is the 200th.
    CHECK(stats.p99Ns == 16'000'000);
    CHECK(stats.averageNs == (((u64{199} * 16) + 200) * 1'000'000) / 200);
    profiler.configure({});
}

TEST_CASE("frameStats: updates while recording and holds still while paused", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    fillHistory(profiler, {10, 10, 10});
    std::vector<u64> scratch;
    const FrameStats before = frameStats(profiler, scratch);

    profiler.setPaused(true);
    profiler.endFrame(); // dropped while paused
    const FrameStats paused = frameStats(profiler, scratch);
    CHECK(paused.frames == before.frames);
    CHECK(paused.averageNs == before.averageNs);
    CHECK(paused.p99Ns == before.p99Ns);
    CHECK(paused.worstNs == before.worstNs);

    profiler.setPaused(false);
    profiler.endFrame();
    CHECK(frameStats(profiler, scratch).frames == before.frames + 1);
    profiler.configure({});
}

TEST_CASE("profilerCsv: a row per frame, oldest first, then the zones of the shown frame",
          "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    fillHistory(profiler, {10, 20, 30});
    ProfileFrame& newest = *profiler.frameByIndex(2);
    addGpuZone(profiler, newest, "sprites", 5'000'000);
    addGpuZone(profiler, newest, "blit", 1'000'000);
    addGpuZone(profiler, newest, "blit", 3'000'000);

    CHECK(profilerCsv(profiler, newest, ZoneSort::Total) == "frame,ms\n"
                                                            "0,10.000\n"
                                                            "1,20.000\n"
                                                            "2,30.000\n"
                                                            "\n"
                                                            "zone,calls,total_ms,avg_ms,max_ms\n"
                                                            "GPU sprites,1,5.000,5.000,5.000\n"
                                                            "GPU blit,2,4.000,2.000,3.000\n");
    // The rows follow the window's sort, and a frame without zones leaves the table empty.
    CHECK(profilerCsv(profiler, newest, ZoneSort::Name) == "frame,ms\n"
                                                           "0,10.000\n"
                                                           "1,20.000\n"
                                                           "2,30.000\n"
                                                           "\n"
                                                           "zone,calls,total_ms,avg_ms,max_ms\n"
                                                           "GPU blit,2,4.000,2.000,3.000\n"
                                                           "GPU sprites,1,5.000,5.000,5.000\n");
    CHECK(profilerCsv(profiler, *profiler.frameByIndex(0), ZoneSort::Total) ==
          "frame,ms\n0,10.000\n1,20.000\n2,30.000\n\nzone,calls,total_ms,avg_ms,max_ms\n");
    profiler.configure({});
}

TEST_CASE("profilerCsv: milliseconds are rounded to three decimals, names are quoted when needed",
          "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    fillHistory(profiler, {1});
    ProfileFrame& frame = *profiler.frameByIndex(0);
    addGpuZone(profiler, frame, "a,\"b\"", 1'234'567);
    addGpuZone(profiler, frame, "round up", 999'500);
    addGpuZone(profiler, frame, "tiny", 4'000);

    const std::string csv = profilerCsv(profiler, frame, ZoneSort::Total);
    CHECK(csv.find("\"GPU a,\"\"b\"\"\",1,1.235,1.235,1.235\n") != std::string::npos);
    CHECK(csv.find("GPU round up,1,1.000,1.000,1.000\n") != std::string::npos);
    CHECK(csv.find("GPU tiny,1,0.004,0.004,0.004\n") != std::string::npos);
    profiler.configure({});
}

TEST_CASE("exportProfilerCsv: writes the CSV to a file", "[debug_ui][profiler]") {
    Profiler& profiler = Profiler::instance();
    fillHistory(profiler, {10, 20});
    ProfileFrame& frame = *profiler.frameByIndex(1);
    addGpuZone(profiler, frame, "sprites", 5'000'000);
    const TemporaryDirectory directory;
    platform::NativeFileSystem fileSystem;

    const std::string path = directory.file("profile.csv");
    REQUIRE(exportProfilerCsv(profiler, frame, ZoneSort::Total, fileSystem, path).has_value());
    const auto bytes = fileSystem.readFile(path);
    REQUIRE(bytes.has_value());
    const std::string written(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    CHECK(written == profilerCsv(profiler, frame, ZoneSort::Total));
    CHECK(written.starts_with("frame,ms\n0,10.000\n1,20.000\n"));

    // A file in a directory that is not there is an error that names the path.
    const auto missing =
        exportProfilerCsv(profiler, frame, ZoneSort::Total, fileSystem, directory.file("none/profile.csv"));
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);
    profiler.configure({});
}

TEST_CASE("profilerCsv: exporting leaves the recording path free of allocations",
          "[debug_ui][profiler][allocation]") {
    Profiler& profiler = Profiler::instance();
    fillHistory(profiler, {10, 20});
    const u32 name = profiler.intern("work");
    const auto frame = [&] {
        Profiler::ThreadState* const state = profiler.beginZone();
        profiler.endZone(*state, name, Profiler::now());
        profiler.endFrame();
    };
    frame(); // warm-up: the thread's buffer
    static_cast<void>(profilerCsv(profiler, *profiler.frame(0), ZoneSort::Total));

    const test::AllocationCounter allocations;
    frame();
    frame();
    CHECK(allocations.count() == 0);
    profiler.configure({});
}

TEST_CASE("ProfilerWindow: draws the export controls while paused and while recording",
          "[debug_ui][profiler]") {
    const OneFrame fixture;
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    ProfilerWindow window;
    debugUi->addWindow("Profiler", [&] { window.draw(fixture.profiler); });
    for (const bool paused : {false, true}) {
        fixture.profiler.setPaused(paused);
        for (int frame = 0; frame < 2; ++frame) {
            debugUi->beginFrame({1000.0F, 700.0F}, Vec2{1.0F}, 1.0F / 60.0F);
            debugUi->drawWindows();
            debugUi->endFrame();
        }
        CHECK(debugUi->drawData()->TotalVtxCount > 0);
    }
    fixture.profiler.setPaused(false);
}
