#pragma once

// GPU timings of debug groups (#371, ADR-0030): with Device::setGpuTiming(true), every debug group of a
// submitted command list (each render pass, the composite, ...) is timed on the GPU, and the results come
// back a few frames later through Device::readGpuTimings(), once the GPU has finished those frames. Nothing
// waits for the GPU.
//
//   device.setGpuTiming(true);
//   // ... frames whose command lists push debug groups, such as "Sprites" ...
//   device.forEachGpuTiming([](const rhi::GpuTiming& timing) { show(timing.name, timing.durationNs()); });
//
// OpenGL measures with timestamp queries (glQueryCounter); Vulkan will use vkCmdWriteTimestamp.

#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::rhi {

/// One timed debug group.
struct GpuTiming {
    /// The group's label; valid during the readGpuTimings() callback only.
    std::string_view name;
    /// When the GPU started and finished the group's commands, in nanoseconds of the CPU's steady clock (the
    /// clock of std::chrono::steady_clock and Profiler::now()), converted from the GPU's clock at the start
    /// of the frame, so it can be drawn next to CPU zones. The conversion is only as exact as that
    /// calibration.
    u64 startNs = 0;
    /// When the GPU finished the group's commands, in the same clock as `startNs`.
    u64 endNs = 0;
    /// Nesting depth among the timed groups of its command list: 0 for an outermost group.
    u16 depth = 0;
    /// The Device::frameNumber() the group was submitted in.
    u64 frame = 0;

    /// How long the group took on the GPU, in nanoseconds.
    [[nodiscard]] u64 durationNs() const noexcept { return endNs - startNs; }
};

/// The callback of Device::readGpuTimings(): `context` is what the caller passed.
using GpuTimingVisitor = void (*)(void* context, const GpuTiming& timing);

} // namespace teserra::rhi
