#pragma once

// The profiler of the editor (#1030): what the last frame spent its time on, as a few named bars from the
// largest to the smallest (sprites, lights, physics, UI, the game's own systems), for the CPU's main thread
// and for the GPU's passes, from the engine profiler (summarizeFrame(), <teserra/core/profile_summary.hpp>).
// The bars change a few times a second, so they can be read; together they are the frame's time.

#include <teserra/core/profile_summary.hpp>
#include <teserra/core/profiler.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/panel.hpp>

#include <string_view>
#include <vector>

namespace teserra::editor {

/// The profiler panel.
class ProfilerPanel final : public Panel {
public:
    /// Bars of the CPU at most; parts past them are left out.
    static constexpr usize kCpuBars = 14;
    /// Bars of the GPU at most.
    static constexpr usize kGpuBars = 8;
    /// The frames between two refreshes of the bars.
    static constexpr u32 kRefreshFrames = 15;

    /// A row of the panel: the name of a part, its bar and its time.
    struct Bar {
        /// The row, hidden while it shows no part.
        ecs::Entity row{};
        /// The part's name.
        ecs::Entity name{};
        /// The filled part of its bar, as long as its share of the frame.
        ecs::Entity meter{};
        /// Its milliseconds and share.
        ecs::Entity time{};
    };

    /// A panel that reads Profiler::instance().
    ProfilerPanel() = default;
    /// A panel that reads `profiler`, which must outlive it: for tests.
    explicit ProfilerPanel(const Profiler& profiler)
        : m_profiler(&profiler) {}

    [[nodiscard]] std::string_view title() const noexcept override { return "Profiler"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The line over the CPU's bars: the frame's time, or why there is nothing to show.
    [[nodiscard]] ecs::Entity cpuHeading() const noexcept { return m_cpuHeading; }
    /// The CPU's rows, shown for the parts of the last refresh, in their order.
    [[nodiscard]] const std::vector<Bar>& cpuBars() const noexcept { return m_cpu; }
    /// The line over the GPU's bars.
    [[nodiscard]] ecs::Entity gpuHeading() const noexcept { return m_gpuHeading; }
    /// The GPU's rows.
    [[nodiscard]] const std::vector<Bar>& gpuBars() const noexcept { return m_gpu; }
    /// The parts of the CPU's frame at the last refresh, largest first.
    [[nodiscard]] const std::vector<ProfileShare>& cpuShares() const noexcept { return m_cpuShares; }

private:
    // Shows `shares` of a frame of `total` nanoseconds in `bars`, hiding the rows past them.
    static void show(EditorContext& context, const std::vector<ProfileShare>& shares, u64 total,
                     const std::vector<Bar>& bars);
    void refresh(EditorContext& context);

    const Profiler* m_profiler = nullptr;
    ecs::Entity m_cpuHeading{};
    ecs::Entity m_gpuHeading{};
    std::vector<Bar> m_cpu;
    std::vector<Bar> m_gpu;
    std::vector<ProfileShare> m_cpuShares;
    std::vector<ProfileShare> m_gpuShares;
    u32 m_age = 0; // frames since the last refresh
};

} // namespace teserra::editor
