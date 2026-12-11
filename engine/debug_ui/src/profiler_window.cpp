#include <teserra/debug_ui/profiler_window.hpp>

#include <teserra/platform/file_system.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

namespace teserra::debugui {

namespace {

constexpr f64 kNsPerMs = 1e6;
constexpr f32 kBudget60 = 1000.0F / 60.0F;
constexpr f32 kBudget30 = 1000.0F / 30.0F;
// Nesting levels whose children are tracked for the self time.
constexpr usize kSelfDepths = 256;
constexpr std::string_view kDefaultCsvName = "teserra_profile.csv";

// `nanoseconds` as milliseconds with three decimals, rounded, without floating point or the locale.
void appendMs(std::string& out, u64 nanoseconds) {
    const u64 micros = (nanoseconds + 500) / 1000;
    const u64 fraction = micros % 1000;
    out += std::to_string(micros / 1000);
    out += '.';
    out += fraction < 100 ? "0" : "";
    out += fraction < 10 ? "0" : "";
    out += std::to_string(fraction);
}

// A CSV field: quoted, with its quotes doubled, if it has a comma, a quote or a line break.
void appendField(std::string& out, std::string_view text) {
    if (text.find_first_of(",\"\r\n") == std::string_view::npos) {
        out += text;
        return;
    }
    out += '"';
    for (const char c : text) {
        out += c;
        if (c == '"') {
            out += '"';
        }
    }
    out += '"';
}

[[nodiscard]] f64 toMs(u64 nanoseconds) noexcept {
    return static_cast<f64>(nanoseconds) / kNsPerMs;
}

// A color per name, stable across frames: the hue comes from the name's ID.
[[nodiscard]] ImU32 zoneColor(u32 name, bool gpu) noexcept {
    const f32 hue = static_cast<f32>((name * 2654435761U) % 360U) / 360.0F;
    f32 r = 0.0F;
    f32 g = 0.0F;
    f32 b = 0.0F;
    ImGui::ColorConvertHSVtoRGB(hue, gpu ? 0.35F : 0.55F, gpu ? 0.75F : 0.85F, r, g, b);
    return ImGui::GetColorU32(ImVec4(r, g, b, 1.0F));
}

// The vsync wait (#425): grey, so that waiting does not look like work.
constexpr ImU32 kVsyncWaitColor = IM_COL32(70, 74, 88, 255);
constexpr ImU32 kVsyncWaitText = IM_COL32(200, 200, 215, 255);

[[nodiscard]] bool isVsyncWait(const Profiler& profiler, const ProfileZone& zone) {
    return profiler.name(zone.name) == kVsyncWaitZoneName;
}

// Longer frames turn from green to yellow to red against the 60 and 30 FPS budgets.
[[nodiscard]] ImU32 frameColor(f32 ms) noexcept {
    if (ms <= kBudget60) {
        return IM_COL32(90, 190, 110, 255);
    }
    return ms <= kBudget30 ? IM_COL32(220, 190, 70, 255) : IM_COL32(220, 80, 70, 255);
}

[[nodiscard]] bool lessBy(ZoneSort sort, const Profiler& profiler, const ZoneStats& a, const ZoneStats& b) {
    switch (sort) {
        case ZoneSort::Name:
            return profiler.name(a.name) < profiler.name(b.name);
        case ZoneSort::Calls:
            return a.calls > b.calls;
        case ZoneSort::Average:
            return a.averageNs() > b.averageNs();
        case ZoneSort::Max:
            return a.maxNs > b.maxNs;
        case ZoneSort::Self:
            return a.selfNs > b.selfNs;
        case ZoneSort::Total:
            break;
    }
    return a.totalNs > b.totalNs;
}

} // namespace

FrameStats frameStats(const Profiler& profiler, std::vector<u64>& scratch) {
    const usize count = profiler.frameCount();
    scratch.clear();
    if (count == 0) {
        return {};
    }
    u64 sum = 0;
    for (usize age = 0; age < count; ++age) {
        const u64 duration = profiler.frame(age)->durationNs();
        scratch.push_back(duration);
        sum += duration;
    }
    // Nearest rank: the smallest time that at least 99 percent of the frames did not exceed.
    const usize rank = ((count * 99) + 99) / 100;
    const auto p99 = scratch.begin() + static_cast<std::ptrdiff_t>(rank - 1);
    std::ranges::nth_element(scratch, p99);
    return FrameStats{.frames = static_cast<u32>(count),
                      .averageNs = sum / count,
                      .p99Ns = *p99,
                      .worstNs = *std::ranges::max_element(scratch)};
}

void aggregateZones(const Profiler& profiler, const ProfileFrame& frame, ZoneSort sort,
                    std::vector<ZoneStats>& rows, std::vector<u32>& slots) {
    rows.clear();
    // slots[name] is the row index + 1 of a name, per lane kind; names are below Profiler::kMaxNames.
    slots.assign(Profiler::kMaxNames * 2, 0);
    const auto addZone = [&](const ProfileZone& zone, u64 selfNs, bool gpu) {
        const usize slot = (zone.name % Profiler::kMaxNames) + (gpu ? Profiler::kMaxNames : 0);
        if (slots[slot] == 0) {
            rows.push_back(ZoneStats{.name = zone.name, .gpu = gpu});
            slots[slot] = static_cast<u32>(rows.size());
        }
        ZoneStats& row = rows[slots[slot] - 1];
        ++row.calls;
        row.totalNs += zone.durationNs();
        row.selfNs += selfNs;
        row.maxNs = std::max(row.maxNs, zone.durationNs());
    };

    // CPU zones of a thread come in the order they ended, so a zone's children come right before it: the time
    // of the zones that ended at each depth since their parent ended is what a parent gives up.
    std::array<u64, kSelfDepths> childNs{};
    u16 thread = 0;
    bool first = true;
    for (const ProfileZone& zone : profiler.zones(frame)) {
        if (first || zone.thread != thread) {
            childNs.fill(0);
            thread = zone.thread;
            first = false;
        }
        const usize child = static_cast<usize>(zone.depth) + 1;
        u64 children = 0;
        if (child < kSelfDepths) {
            children = childNs[child];
            childNs[child] = 0;
        }
        if (zone.depth < kSelfDepths) {
            childNs[zone.depth] += zone.durationNs();
        }
        addZone(zone, zone.durationNs() - std::min(children, zone.durationNs()), false);
    }

    // GPU zones can come in any order, so a zone's children are the zones one level deeper inside its time.
    for (const ProfileZone& zone : frame.gpuZones) {
        u64 children = 0;
        for (const ProfileZone& other : frame.gpuZones) {
            if (other.depth == zone.depth + 1 && other.startNs >= zone.startNs && other.endNs <= zone.endNs) {
                children += other.durationNs();
            }
        }
        addZone(zone, zone.durationNs() - std::min(children, zone.durationNs()), true);
    }
    std::ranges::stable_sort(rows, [&](const ZoneStats& a, const ZoneStats& b) {
        if (a.gpu != b.gpu) {
            return !a.gpu; // CPU rows first
        }
        return lessBy(sort, profiler, a, b);
    });
}

std::string profilerCsv(const Profiler& profiler, const ProfileFrame& frame, ZoneSort sort) {
    std::string csv = "frame,ms\n";
    for (usize age = profiler.frameCount(); age-- > 0;) { // oldest first
        const ProfileFrame& past = *profiler.frame(age);
        csv += std::to_string(past.index);
        csv += ',';
        appendMs(csv, past.durationNs());
        csv += '\n';
    }
    csv += "\nzone,calls,total_ms,avg_ms,max_ms\n";
    std::vector<ZoneStats> rows;
    std::vector<u32> slots;
    aggregateZones(profiler, frame, sort, rows, slots);
    std::string name;
    for (const ZoneStats& row : rows) {
        name = row.gpu ? "GPU " : "";
        name += profiler.name(row.name);
        appendField(csv, name);
        csv += ',';
        csv += std::to_string(row.calls);
        csv += ',';
        appendMs(csv, row.totalNs);
        csv += ',';
        appendMs(csv, row.averageNs());
        csv += ',';
        appendMs(csv, row.maxNs);
        csv += '\n';
    }
    return csv;
}

Result<void> exportProfilerCsv(const Profiler& profiler, const ProfileFrame& frame, ZoneSort sort,
                               platform::FileSystem& fileSystem, std::string_view path) {
    const std::string csv = profilerCsv(profiler, frame, sort);
    return fileSystem.writeFile(path, std::as_bytes(std::span(csv)));
}

void ProfilerWindow::draw(Profiler& profiler) {
    refreshThreadNames(profiler);
    const ProfileFrame* frame = m_selected ? profiler.frameByIndex(*m_selected) : profiler.frame(0);
    if (frame == nullptr && m_selected) {
        m_selected.reset(); // the picked frame left the history
        frame = profiler.frame(0);
    }
    if (frame == nullptr) {
        ImGui::TextDisabled(profiler.isRecording() ? "No frames recorded yet." : "Recording is off.");
        bool recording = profiler.isRecording();
        if (ImGui::Checkbox("Record", &recording)) {
            profiler.setRecording(recording);
        }
        return;
    }
    drawToolbar(profiler, *frame);
    drawStats(profiler);
    drawExport(profiler, *frame);
    drawHistory(profiler, frame->index);
    ImGui::SeparatorText("Timeline");
    drawTimeline(profiler, *frame);
    ImGui::SeparatorText("Zones");
    drawTable(profiler, *frame);
}

void ProfilerWindow::refreshThreadNames(const Profiler& profiler) {
    const u16 count = profiler.threadCount();
    if (m_threadNames.size() == count) {
        return;
    }
    m_threadNames.resize(count);
    for (u16 thread = 0; thread < count; ++thread) {
        m_threadNames[thread] = profiler.threadName(thread);
    }
}

void ProfilerWindow::drawToolbar(Profiler& profiler, const ProfileFrame& frame) {
    bool paused = profiler.isPaused();
    if (ImGui::Checkbox("Pause", &paused)) {
        profiler.setPaused(paused);
    }
    ImGui::SameLine();
    bool recording = profiler.isRecording();
    if (ImGui::Checkbox("Record", &recording)) {
        profiler.setRecording(recording);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_selected.has_value());
    if (ImGui::Button("Latest")) {
        m_selected.reset();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Reset zoom")) {
        m_viewStart = 0.0;
        m_viewLength = 1.0;
    }
    ImGui::Text("Frame %llu: %.2f ms, %u zones", static_cast<unsigned long long>(frame.index),
                toMs(frame.durationNs()), static_cast<unsigned>(profiler.zones(frame).size()));
    ImGui::SameLine();
    if (const u64 waitNs = std::min(vsyncWaitNs(profiler, frame), frame.durationNs()); waitNs != 0) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kVsyncWaitText),
                           "Vsync on: CPU %.2f ms + wait %.2f ms", toMs(frame.durationNs() - waitNs),
                           toMs(waitNs));
    } else {
        ImGui::TextDisabled("Vsync off");
    }
    if (profiler.droppedZones() != 0) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.9F, 0.7F, 0.3F, 1.0F), "(%llu zones dropped)",
                           static_cast<unsigned long long>(profiler.droppedZones()));
    }
}

void ProfilerWindow::drawStats(const Profiler& profiler) {
    const FrameStats stats = frameStats(profiler, m_frameTimes);
    // The same colors as the frame graph, against the 60 and 30 FPS budgets.
    const auto colored = [](const char* label, u64 nanoseconds) {
        const f32 ms = static_cast<f32>(toMs(nanoseconds));
        ImGui::TextUnformatted(label);
        ImGui::SameLine(0.0F, 0.0F);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(frameColor(ms)), "%.2f ms", static_cast<f64>(ms));
    };
    ImGui::Text("Last %u frames:", stats.frames);
    ImGui::SameLine();
    colored("avg ", stats.averageNs);
    ImGui::SameLine();
    ImGui::TextDisabled("(%.0f FPS)", stats.averageFps());
    ImGui::SameLine();
    colored("   p99 ", stats.p99Ns);
    ImGui::SameLine();
    colored("   worst ", stats.worstNs);
}

void ProfilerWindow::drawExport(const Profiler& profiler, const ProfileFrame& frame) {
    // Only while paused: the history stands still, so the file matches what the window shows.
    const bool paused = profiler.isPaused();
    ImGui::BeginDisabled(!paused);
    const bool clicked = ImGui::Button("Export CSV");
    ImGui::EndDisabled();
    if (!paused && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Pause to export the frames in the history");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##csvPath", "file (empty: teserra_profile.csv next to the executable)",
                             m_exportPath.data(), m_exportPath.size());
    if (clicked) {
        exportCsv(profiler, frame);
    }
    if (!m_exportStatus.empty()) {
        if (m_exportFailed) {
            ImGui::TextColored(ImVec4(0.9F, 0.4F, 0.3F, 1.0F), "%s", m_exportStatus.c_str());
        } else {
            ImGui::TextDisabled("%s", m_exportStatus.c_str());
        }
    }
}

void ProfilerWindow::exportCsv(const Profiler& profiler, const ProfileFrame& frame) {
    platform::NativeFileSystem fileSystem;
    std::string path = m_exportPath.data();
    if (path.empty()) {
        const Result<std::string> directory = fileSystem.executableDirectory();
        if (!directory) {
            m_exportFailed = true;
            m_exportStatus = "Export failed: " + directory.error().message;
            return;
        }
        path = *directory + "/" + std::string(kDefaultCsvName);
    }
    const Result<void> result = exportProfilerCsv(profiler, frame, m_sort, fileSystem, path);
    m_exportFailed = !result;
    if (result) {
        m_exportStatus = "Exported " + std::to_string(profiler.frameCount()) +
                         " frames and the zones of frame " + std::to_string(frame.index) + " to " + path;
    } else {
        m_exportStatus = "Export failed: " + result.error().message;
    }
}

void ProfilerWindow::drawHistory(const Profiler& profiler, u64 shownIndex) {
    const usize count = std::min(profiler.frameCount(), m_historyValues.size());
    f32 longest = kBudget30;
    for (usize age = 0; age < count; ++age) {
        longest = std::max(longest, static_cast<f32>(toMs(profiler.frame(age)->durationNs())));
    }
    const f32 width = ImGui::GetContentRegionAvail().x;
    const f32 height = ImGui::GetFontSize() * 4.0F;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##history", ImVec2(std::max(width, 1.0F), height));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), IM_COL32(25, 25, 30, 255));

    const f32 barWidth = width / static_cast<f32>(m_historyValues.size());
    const auto yOf = [&](f32 ms) { return origin.y + height - (ms / longest * height); };
    for (usize age = 0; age < count; ++age) {
        const ProfileFrame& frame = *profiler.frame(age);
        const f32 ms = static_cast<f32>(toMs(frame.durationNs()));
        const f32 right = origin.x + width - (static_cast<f32>(age) * barWidth);
        const f32 left = right - std::max(barWidth - 1.0F, 1.0F);
        const bool shown = frame.index == shownIndex;
        draw.AddRectFilled(ImVec2(left, yOf(ms)), ImVec2(right, origin.y + height),
                           shown ? IM_COL32(240, 240, 255, 255) : frameColor(ms));
        if (hovered && ImGui::GetMousePos().x >= left && ImGui::GetMousePos().x < right) {
            ImGui::SetTooltip("Frame %llu: %.2f ms", static_cast<unsigned long long>(frame.index),
                              static_cast<f64>(ms));
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_selected = frame.index;
            }
        }
    }
    for (const f32 budget : {kBudget60, kBudget30}) {
        draw.AddLine(ImVec2(origin.x, yOf(budget)), ImVec2(origin.x + width, yOf(budget)),
                     IM_COL32(255, 255, 255, 60));
    }
    std::array<char, 48> label{};
    std::snprintf(label.data(), label.size(), "%.1f ms", static_cast<f64>(longest));
    draw.AddText(ImVec2(origin.x + 4.0F, origin.y + 2.0F), IM_COL32(200, 200, 200, 255), label.data());
}

void ProfilerWindow::drawTimeline(const Profiler& profiler, const ProfileFrame& frame) {
    const std::span<const ProfileZone> zones = profiler.zones(frame);
    // Lanes: the threads with zones in this frame, in thread order, then the GPU; each as deep as its zones.
    std::array<u16, 64> depthOf{};
    std::array<bool, 64> present{};
    for (const ProfileZone& zone : zones) {
        if (zone.thread < depthOf.size()) {
            present[zone.thread] = true;
            depthOf[zone.thread] = std::max<u16>(depthOf[zone.thread], static_cast<u16>(zone.depth + 1));
        }
    }
    u16 gpuDepth = 0;
    for (const ProfileZone& zone : frame.gpuZones) {
        gpuDepth = std::max<u16>(gpuDepth, static_cast<u16>(zone.depth + 1));
    }

    const f32 row = ImGui::GetFontSize() + 4.0F;
    const f32 laneLabel = row;
    f32 height = 0.0F;
    for (usize thread = 0; thread < present.size(); ++thread) {
        height += present[thread] ? laneLabel + (static_cast<f32>(depthOf[thread]) * row) : 0.0F;
    }
    height += gpuDepth != 0 ? laneLabel + (static_cast<f32>(gpuDepth) * row) : 0.0F;
    height = std::max(height, row * 2.0F);

    const f32 width = std::max(ImGui::GetContentRegionAvail().x, 1.0F);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##timeline", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();

    // Zoom around the mouse with the wheel, pan by dragging, reset with a double click.
    if (hovered && io.MouseWheel != 0.0F) {
        const f64 mouse = static_cast<f64>((io.MousePos.x - origin.x) / width);
        const f64 at = m_viewStart + (mouse * m_viewLength);
        m_viewLength = std::clamp(m_viewLength * (io.MouseWheel > 0.0F ? 0.8 : 1.25), 1e-5, 1.0);
        m_viewStart = at - (mouse * m_viewLength);
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        m_viewStart -= static_cast<f64>(io.MouseDelta.x / width) * m_viewLength;
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        m_viewStart = 0.0;
        m_viewLength = 1.0;
    }
    m_viewStart = std::clamp(m_viewStart, 0.0, 1.0 - m_viewLength);

    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImVec2 end(origin.x + width, origin.y + height);
    draw.AddRectFilled(origin, end, IM_COL32(20, 20, 24, 255));
    draw.PushClipRect(origin, end, true);
    // The frame, widened to the GPU work it submitted, which runs on after the CPU's frame ends.
    u64 rangeStart = frame.startNs;
    u64 rangeEnd = frame.endNs;
    for (const ProfileZone& zone : frame.gpuZones) {
        rangeStart = std::min(rangeStart, zone.startNs);
        rangeEnd = std::max(rangeEnd, zone.endNs);
    }
    const f64 duration = static_cast<f64>(std::max<u64>(rangeEnd - rangeStart, 1));
    const auto xOf = [&](u64 ns) {
        const f64 fraction = (static_cast<f64>(ns) - static_cast<f64>(rangeStart)) / duration;
        return origin.x + static_cast<f32>((fraction - m_viewStart) / m_viewLength * static_cast<f64>(width));
    };
    ImFont* const font = ImGui::GetFont();
    const f32 fontSize = ImGui::GetFontSize();
    const ImVec2 mouse = io.MousePos;
    const ProfileZone* hoveredZone = nullptr;

    const auto drawLane = [&](std::string_view label, f32 top, std::span<const ProfileZone> laneZones,
                              u16 thread, bool gpu) {
        draw.AddText(font, fontSize, ImVec2(origin.x + 4.0F, top + 2.0F), IM_COL32(170, 170, 180, 255),
                     label.data(), label.data() + label.size());
        const f32 zonesTop = top + laneLabel;
        for (const ProfileZone& zone : laneZones) {
            if (!gpu && zone.thread != thread) {
                continue;
            }
            const f32 left = std::max(xOf(zone.startNs), origin.x);
            const f32 right = std::min(std::max(xOf(zone.endNs), left + 1.0F), end.x);
            if (right < origin.x || left > end.x) {
                continue;
            }
            const f32 y = zonesTop + (static_cast<f32>(zone.depth) * row);
            const ImVec2 min(left, y);
            const ImVec2 max(right, y + row - 1.0F);
            const bool vsyncWait = !gpu && isVsyncWait(profiler, zone);
            draw.AddRectFilled(min, max, vsyncWait ? kVsyncWaitColor : zoneColor(zone.name, gpu));
            if (right - left > fontSize * 2.0F) {
                const std::string_view name = profiler.name(zone.name);
                const ImVec4 clip(left + 2.0F, y, right - 2.0F, y + row);
                draw.AddText(font, fontSize, ImVec2(left + 3.0F, y + 2.0F),
                             vsyncWait ? kVsyncWaitText : IM_COL32(15, 15, 15, 255), name.data(),
                             name.data() + name.size(), 0.0F, &clip);
            }
            if (hovered && mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y) {
                hoveredZone = &zone;
            }
        }
        return zonesTop;
    };

    f32 top = origin.y;
    for (usize thread = 0; thread < present.size(); ++thread) {
        if (!present[thread]) {
            continue;
        }
        const std::string_view label = thread < m_threadNames.size() ? std::string_view(m_threadNames[thread])
                                                                     : std::string_view("Thread");
        drawLane(label, top, zones, static_cast<u16>(thread), false);
        top += laneLabel + (static_cast<f32>(depthOf[thread]) * row);
        draw.AddLine(ImVec2(origin.x, top), ImVec2(end.x, top), IM_COL32(255, 255, 255, 25));
    }
    if (gpuDepth != 0) {
        drawLane("GPU", top, frame.gpuZones, Profiler::kGpuThread, true);
    }
    draw.PopClipRect();

    if (hoveredZone != nullptr) {
        const std::string_view name = profiler.name(hoveredZone->name);
        ImGui::BeginTooltip();
        ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());
        ImGui::Text("%.3f ms", toMs(hoveredZone->durationNs()));
        ImGui::TextDisabled("starts at %.3f ms of the frame",
                            (static_cast<f64>(hoveredZone->startNs) - static_cast<f64>(frame.startNs)) /
                                kNsPerMs);
        ImGui::EndTooltip();
    }
    ImGui::TextDisabled("Wheel: zoom   Drag: pan   Double-click: whole frame   (%.3f ms visible)",
                        toMs(rangeEnd - rangeStart) * m_viewLength);
}

u64 vsyncWaitNs(const Profiler& profiler, const ProfileFrame& frame) {
    u64 total = 0;
    for (const ProfileZone& zone : profiler.zones(frame)) {
        if (isVsyncWait(profiler, zone)) {
            total += zone.durationNs();
        }
    }
    return total;
}

void ProfilerWindow::drawTable(const Profiler& profiler, const ProfileFrame& frame) {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg |
                                       ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY |
                                       ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##zones", 7, kFlags, ImVec2(0.0F, ImGui::GetFontSize() * 14.0F))) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Zone", ImGuiTableColumnFlags_WidthStretch, 3.0F,
                            static_cast<ImGuiID>(ZoneSort::Name));
    ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_None, 1.0F, static_cast<ImGuiID>(ZoneSort::Calls));
    ImGui::TableSetupColumn("Total ms",
                            ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending,
                            1.2F, static_cast<ImGuiID>(ZoneSort::Total));
    ImGui::TableSetupColumn("Self ms", ImGuiTableColumnFlags_PreferSortDescending, 1.2F,
                            static_cast<ImGuiID>(ZoneSort::Self));
    ImGui::TableSetupColumn("Avg ms", ImGuiTableColumnFlags_PreferSortDescending, 1.2F,
                            static_cast<ImGuiID>(ZoneSort::Average));
    ImGui::TableSetupColumn("Max ms", ImGuiTableColumnFlags_PreferSortDescending, 1.2F,
                            static_cast<ImGuiID>(ZoneSort::Max));
    ImGui::TableSetupColumn("% frame", ImGuiTableColumnFlags_NoSort, 1.0F);
    ImGui::TableHeadersRow();
    if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs();
        specs != nullptr && specs->SpecsCount > 0) {
        m_sort = static_cast<ZoneSort>(specs->Specs[0].ColumnUserID);
    }

    aggregateZones(profiler, frame, m_sort, m_rows, m_slots);
    const f64 frameMs = std::max(toMs(frame.durationNs()), 1e-6);
    for (const ZoneStats& stats : m_rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const std::string_view name = profiler.name(stats.name);
        if (stats.gpu) {
            ImGui::TextColored(ImVec4(0.6F, 0.8F, 1.0F, 1.0F), "GPU %.*s", static_cast<int>(name.size()),
                               name.data());
        } else {
            ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());
        }
        ImGui::TableNextColumn();
        ImGui::Text("%u", stats.calls);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", toMs(stats.totalNs));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", toMs(stats.selfNs));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", toMs(stats.averageNs()));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", toMs(stats.maxNs));
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", toMs(stats.totalNs) / frameMs * 100.0);
    }
    ImGui::EndTable();
}

} // namespace teserra::debugui
