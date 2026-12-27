#include <teserra/editor/panels/profiler.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>

#include <algorithm>
#include <format>
#include <string>

namespace teserra::editor {

namespace {

f64 milliseconds(u64 nanoseconds) noexcept {
    return static_cast<f64>(nanoseconds) / 1.0e6;
}

} // namespace

void ProfilerPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = metrics.padding;
    ecs::World& world = ui.scene().world();
    const ecs::Entity list = ui.scrolling(root, styles::kPanel);
    const auto rows = [&](usize count, std::vector<Bar>& bars) {
        for (usize index = 0; index < count; ++index) {
            Bar bar;
            bar.row = ui.row(list, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, padding,
                             Vec4{padding, 2.0F, padding, 2.0F});
            bar.name = ui.text(bar.row, std::string(), styles::kText, {150.0F, 0.0F});
            const ecs::Entity track = ui.box(bar.row, Vec2{0.0F}, styles::kMeterTrack, 1.0F);
            bar.meter = ui.rect(track,
                                scene::UiRect{.anchorMin = Vec2{0.0F},
                                              .anchorMax = Vec2{0.0F, 1.0F},
                                              .pivot = Vec2{0.0F},
                                              .size = Vec2{0.0F}},
                                styles::kMeter);
            bar.time = ui.text(bar.row, std::string(), styles::kTextMuted, {110.0F, 0.0F});
            world.get<scene::Text>(bar.time).align = scene::TextAlign::Right;
            world.get<scene::UiRect>(bar.row).visible = false;
            bars.push_back(bar);
        }
    };
    m_cpuHeading = ui.text(list, std::string(), styles::kTextMuted, {0.0F, metrics.rowHeight});
    rows(kCpuBars, m_cpu);
    m_gpuHeading = ui.text(list, std::string(), styles::kTextMuted, {0.0F, metrics.rowHeight});
    rows(kGpuBars, m_gpu);
    m_age = kRefreshFrames; // the first update shows the newest frame
}

void ProfilerPanel::update(EditorContext& context) {
    if (++m_age < kRefreshFrames) {
        return;
    }
    m_age = 0;
    refresh(context);
}

void ProfilerPanel::refresh(EditorContext& context) {
    const Profiler& profiler = m_profiler != nullptr ? *m_profiler : Profiler::instance();
    const ProfileFrame* frame = profiler.frame(0);
    if (frame == nullptr || frame->durationNs() == 0) {
        context.ui.setText(m_cpuHeading,
                           TESERRA_WITH_PROFILER != 0
                               ? "No frame measured yet."
                               : "This build measures nothing: it is built without TESERRA_WITH_PROFILER.");
        context.ui.setText(m_gpuHeading, std::string());
        m_cpuShares.clear();
        show(context, m_cpuShares, 1, m_cpu);
        show(context, m_cpuShares, 1, m_gpu);
        return;
    }
    summarizeFrame(profiler, *frame, defaultProfileGroups(), m_cpuShares);
    context.ui.setText(m_cpuHeading, std::format("CPU, main thread: {:.2f} ms ({:.0f} FPS)",
                                                 milliseconds(frame->durationNs()),
                                                 1.0e9 / static_cast<f64>(frame->durationNs())));
    show(context, m_cpuShares, frame->durationNs(), m_cpu);

    // The GPU's times come a few frames late: the newest frame that has them.
    m_gpuShares.clear();
    for (usize age = 0; age < profiler.frameCount() && age < 4; ++age) {
        const ProfileFrame* recent = profiler.frame(age);
        if (recent != nullptr && !recent->gpuZones.empty()) {
            summarizeGpuFrame(profiler, *recent, m_gpuShares);
            break;
        }
    }
    u64 gpuTotal = 0;
    for (const ProfileShare& share : m_gpuShares) {
        gpuTotal += share.ns;
    }
    context.ui.setText(m_gpuHeading, m_gpuShares.empty()
                                         ? std::string("GPU: no times from this device.")
                                         : std::format("GPU, passes: {:.2f} ms", milliseconds(gpuTotal)));
    show(context, m_gpuShares, std::max(gpuTotal, u64{1}), m_gpu);
}

void ProfilerPanel::show(EditorContext& context, const std::vector<ProfileShare>& shares, u64 total,
                         const std::vector<Bar>& bars) {
    ecs::World& world = context.ui.scene().world();
    for (usize index = 0; index < bars.size(); ++index) {
        const Bar& bar = bars[index];
        const bool shown = index < shares.size();
        world.get<scene::UiRect>(bar.row).visible = shown;
        if (!shown) {
            continue;
        }
        const ProfileShare& share = shares[index];
        const f32 part = std::clamp(static_cast<f32>(share.ns) / static_cast<f32>(total), 0.0F, 1.0F);
        world.get<scene::UiRect>(bar.meter).anchorMax.x = part;
        context.ui.setText(bar.name, std::string(share.name));
        context.ui.setText(bar.time,
                           std::format("{:.2f} ms  {:.0f}%", milliseconds(share.ns), part * 100.0F));
    }
}

} // namespace teserra::editor
