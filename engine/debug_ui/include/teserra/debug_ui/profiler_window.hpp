#pragma once

// The debug UI's Profiler window (#370, ADR-0030): the engine profiler's last frames as a frame-time graph to
// pick a frame from, a timeline of the picked frame with a lane per thread (and the GPU's, #371), and a table
// of its zones by name. A line above the graph gives the average, 99th percentile and worst frame time of
// the history (#424), and the history can be exported as CSV while paused (#426). With vsync on, the zone in
// which the CPU waits for the display (kVsyncWaitZoneName, #425) has its own color, and the frame line splits
// the frame into CPU time and that wait.
//
//   ProfilerWindow profilerWindow;
//   debugUi.addWindow("Profiler", [&] { profilerWindow.draw(Profiler::instance()); });

#include <teserra/core/profiler.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::platform {
class FileSystem;
}

namespace teserra::debugui {

/// One row of the zone table: every zone of a frame with one name, on any thread.
struct ZoneStats {
    /// The zone's name in the profiler's name table (Profiler::name()).
    u32 name = 0;
    /// The zones with this name; on the GPU lane they are counted separately (`gpu`).
    u32 calls = 0;
    /// The time of all the zones with this name together, in nanoseconds.
    u64 totalNs = 0;
    /// The total minus the time of the zones nested directly inside (summed per name), so a parent such as
    /// "Render" shows only what it spends itself.
    u64 selfNs = 0;
    /// The longest of the zones with this name, in nanoseconds.
    u64 maxNs = 0;
    /// Whether the zones are GPU zones.
    bool gpu = false;

    /// The average time of a zone, in nanoseconds; 0 without calls.
    [[nodiscard]] u64 averageNs() const noexcept { return calls != 0 ? totalNs / calls : 0; }
};

/// How the zone table is sorted.
enum class ZoneSort : u8 {
    Name,
    Calls,
    Total,
    Average,
    Max,
    Self,
};

/// The frame times of a profiler's history: what the Profiler window sums up in one line.
struct FrameStats {
    /// The frames in the history; the other fields are 0 when there are none.
    u32 frames = 0;
    /// The average frame time, in nanoseconds.
    u64 averageNs = 0;
    /// The 99th percentile (nearest rank): 99 in 100 frames took no longer.
    u64 p99Ns = 0;
    /// The longest frame time, in nanoseconds.
    u64 worstNs = 0;

    /// Frames per second at the average frame time, or 0 without frames.
    [[nodiscard]] f64 averageFps() const noexcept {
        return averageNs != 0 ? 1e9 / static_cast<f64>(averageNs) : 0.0;
    }
};

/// The average, 99th percentile and worst frame time over every frame in `profiler`'s history. `scratch` is
/// memory for sorting, reused between calls.
[[nodiscard]] FrameStats frameStats(const Profiler& profiler, std::vector<u64>& scratch);

/// The time `frame`'s CPU zones named kVsyncWaitZoneName took (#425): the CPU waiting for the display with
/// vsync on, not working. 0 when vsync is off or the backend does not wait.
[[nodiscard]] u64 vsyncWaitNs(const Profiler& profiler, const ProfileFrame& frame);

/// The rows of `frame`'s zones (CPU, then GPU), grouped by name and sorted by `sort` (descending, except
/// Name), into `rows`, whose memory is reused. `slots` is scratch memory, reused too. A zone's self time is
/// its duration minus its direct children's, found from the depth recorded per thread (zones nested deeper
/// than 255 levels count as leaves).
void aggregateZones(const Profiler& profiler, const ProfileFrame& frame, ZoneSort sort,
                    std::vector<ZoneStats>& rows, std::vector<u32>& slots);

/// The history as CSV text for a spreadsheet: a `frame,ms` row for every frame in the history, oldest first,
/// then an empty line and a `zone,calls,total_ms,avg_ms,max_ms` row for every zone name of `frame` (the table
/// of the Profiler window, sorted by `sort`; GPU zones are named "GPU <name>"). Times are in milliseconds
/// with three decimals. `frame` is a frame of `profiler`'s history. Only reads the profiler, so recording
/// goes on undisturbed.
[[nodiscard]] std::string profilerCsv(const Profiler& profiler, const ProfileFrame& frame, ZoneSort sort);

/// Writes profilerCsv() to the file at `path` through `fileSystem`, replacing it. The errors are
/// FileSystem::writeFile()'s.
[[nodiscard]] Result<void> exportProfilerCsv(const Profiler& profiler, const ProfileFrame& frame,
                                             ZoneSort sort, platform::FileSystem& fileSystem,
                                             std::string_view path);

/// The frames' bar graph, timeline and table, and what is selected and how far the timeline is zoomed.
class ProfilerWindow {
public:
    /// Draws into the current ImGui window. Reads `profiler` on the thread that calls its endFrame().
    void draw(Profiler& profiler);

    /// The frame picked in the graph, or std::nullopt while the window follows the newest frame.
    [[nodiscard]] std::optional<u64> selectedFrame() const noexcept { return m_selected; }

private:
    void drawToolbar(Profiler& profiler, const ProfileFrame& frame);
    void drawStats(const Profiler& profiler);
    void drawExport(const Profiler& profiler, const ProfileFrame& frame);
    void exportCsv(const Profiler& profiler, const ProfileFrame& frame);
    void drawHistory(const Profiler& profiler, u64 shownIndex);
    void drawTimeline(const Profiler& profiler, const ProfileFrame& frame);
    void drawTable(const Profiler& profiler, const ProfileFrame& frame);
    void refreshThreadNames(const Profiler& profiler);

    std::optional<u64> m_selected;
    // The visible part of the frame in the timeline, as fractions of its duration.
    f64 m_viewStart = 0.0;
    f64 m_viewLength = 1.0;
    ZoneSort m_sort = ZoneSort::Total;
    std::vector<ZoneStats> m_rows;
    std::vector<u32> m_slots;
    std::vector<u64> m_frameTimes;
    // Where Export CSV writes (empty: "teserra_profile.csv" next to the executable), and how the last export
    // went.
    std::array<char, 512> m_exportPath{};
    std::string m_exportStatus;
    bool m_exportFailed = false;
    std::vector<std::string> m_threadNames;
    std::array<f32, 512> m_historyValues{};
};

} // namespace teserra::debugui
