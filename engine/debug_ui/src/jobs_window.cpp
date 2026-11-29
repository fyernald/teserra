#include <teserra/debug_ui/jobs_window.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <thread>
#include <utility>

namespace teserra::debugui {

namespace {

constexpr f64 kNanosecondsPerSecond = 1e9;

[[nodiscard]] f32 share(u64 busyNanoseconds, f64 intervalSeconds) noexcept {
    const f64 value = static_cast<f64>(busyNanoseconds) / (intervalSeconds * kNanosecondsPerSecond);
    return static_cast<f32>(std::clamp(value, 0.0, 1.0));
}

[[nodiscard]] f64 steadySeconds() noexcept {
    return std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Green when idle, yellow around half, red when saturated.
[[nodiscard]] ImVec4 loadColor(f32 load) noexcept {
    const f32 red = std::min(1.0F, load * 2.0F);
    const f32 green = std::min(1.0F, (1.0F - load) * 2.0F);
    return {red * 0.85F, green * 0.75F, 0.2F, 1.0F};
}

void loadBar(const char* label, f32 load) {
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, loadColor(load));
    std::array<char, 16> overlay{};
    std::snprintf(overlay.data(), overlay.size(), "%.0f %%", static_cast<double>(load * 100.0F));
    ImGui::ProgressBar(load, ImVec2(-1.0F, 0.0F), overlay.data());
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0F, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(label);
}

} // namespace

void JobsMonitor::take(const JobSystem& jobs, f64 nowSeconds, JobsSnapshot& into) const {
    into.seconds = nowSeconds;
    into.stats = jobs.stats();
    into.workers.resize(jobs.workerCount());
    for (u32 index = 0; index < jobs.workerCount(); ++index) {
        into.workers[index] = jobs.workerStats(index);
    }
}

bool JobsMonitor::sample(const JobSystem& jobs, f64 nowSeconds) {
    if (!m_previous) {
        m_previous.emplace();
        take(jobs, nowSeconds, *m_previous);
        return false;
    }
    JobsSnapshot& previous = *m_previous;
    const bool restarted =
        jobs.workerCount() != previous.workers.size() || jobs.stats().submitted < previous.stats.submitted;
    if (restarted) {
        take(jobs, nowSeconds, previous);
        m_load = {};
        return false;
    }
    const f64 interval = nowSeconds - previous.seconds;
    if (interval < kIntervalSeconds) {
        return false;
    }

    take(jobs, nowSeconds, m_current);
    m_load.workers.resize(m_current.workers.size());
    f32 total = 0.0F;
    for (usize index = 0; index < m_current.workers.size(); ++index) {
        const u64 busy = m_current.workers[index].busyNanoseconds - previous.workers[index].busyNanoseconds;
        m_load.workers[index] = share(busy, interval);
        total += m_load.workers[index];
    }
    m_load.average = m_current.workers.empty() ? 0.0F : total / static_cast<f32>(m_current.workers.size());
    m_load.helpers = share(m_current.stats.helpedNanoseconds - previous.stats.helpedNanoseconds, interval);
    m_load.jobsPerSecond = static_cast<f64>(m_current.stats.submitted - previous.stats.submitted) / interval;
    m_load.inlinePerSecond =
        static_cast<f64>(m_current.stats.ranInline - previous.stats.ranInline) / interval;
    std::swap(previous, m_current);
    return true;
}

void JobsWindow::draw(const JobSystem& jobs, bool* parallelSystems) {
    if (m_monitor.sample(jobs, steadySeconds())) {
        m_history[m_historyNext] = m_monitor.load().average * 100.0F;
        m_historyNext = (m_historyNext + 1) % kHistory;
        m_historyCount = std::min(m_historyCount + 1, kHistory);
    }
    const JobsLoad& load = m_monitor.load();

    // Worker count: the slider edits a copy; Apply hands it to the owner, which restarts the pool between
    // frames.
    const int current = static_cast<int>(jobs.workerCount());
    if (m_editedWorkers < 0) {
        m_editedWorkers = current;
    }
    const int hardware = static_cast<int>(std::max(1U, std::thread::hardware_concurrency()));
    ImGui::Text("Workers: %d (hardware threads: %d)", current, hardware);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
    ImGui::SliderInt("##workers", &m_editedWorkers, 0, std::max(hardware, current));
    ImGui::SameLine();
    ImGui::BeginDisabled(m_editedWorkers == current);
    if (ImGui::Button("Apply")) {
        m_requested = static_cast<u32>(m_editedWorkers);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Serial")) {
        m_editedWorkers = 0;
        m_requested = 0U;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("0 workers: every job runs on the main thread, as without the job system");
    }
    if (parallelSystems != nullptr) {
        ImGui::Checkbox("Parallel systems", parallelSystems);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Run waves of .parallel() ECS systems at the same time; off runs them one by one");
        }
    }

    ImGui::SeparatorText("Load");
    if (load.workers.size() != jobs.workerCount()) {
        ImGui::TextDisabled("Measuring...");
    } else {
        std::array<char, 24> label{};
        for (usize index = 0; index < load.workers.size(); ++index) {
            std::snprintf(label.data(), label.size(), "worker %zu", index);
            loadBar(label.data(), load.workers[index]);
        }
        loadBar("waiting threads", load.helpers);
    }

    const int offset = m_historyCount == kHistory ? static_cast<int>(m_historyNext) : 0;
    std::array<char, 32> overlay{};
    std::snprintf(overlay.data(), overlay.size(), "mean load %.0f %%",
                  static_cast<double>(load.average * 100.0F));
    ImGui::PlotLines("##load", m_history.data(), static_cast<int>(m_historyCount), offset, overlay.data(),
                     0.0F, 100.0F, ImVec2(-1.0F, ImGui::GetFontSize() * 4.0F));

    ImGui::SeparatorText("Jobs");
    const JobSystemStats stats = jobs.stats();
    ImGui::Text("%.0f jobs/s, %.0f inline/s", load.jobsPerSecond, load.inlinePerSecond);
    ImGui::Text("Queue high-water mark: %u", stats.queueHighWater);
    ImGui::Text("Since start: %llu jobs, %llu inline, %llu run by waiting threads",
                static_cast<unsigned long long>(stats.submitted),
                static_cast<unsigned long long>(stats.ranInline),
                static_cast<unsigned long long>(stats.helped));
}

std::optional<u32> JobsWindow::takeRequestedWorkerCount() noexcept {
    return std::exchange(m_requested, std::nullopt);
}

} // namespace teserra::debugui
