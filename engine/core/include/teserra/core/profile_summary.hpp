#pragma once

// A frame of the engine profiler in a few named parts (docs/architecture/memory-and-performance.md#profiling,
// #1030): what the main thread spent its time on, as sprites, lights, physics, UI or the game's own systems,
// each the self time of the zones whose names it holds, from largest to smallest. Simpler to read than the
// Profiler window's tree of zones, for people who make games rather than engines. The parts and the rest add
// up to the frame time.
//
//   std::vector<ProfileShare> shares;
//   summarizeFrame(profiler, *profiler.frame(0), defaultProfileGroups(), shares);
//   for (const ProfileShare& share : shares) { draw a bar of share.ns / frame.durationNs() }

#include <teserra/core/profiler.hpp>
#include <teserra/core/types.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace teserra {

/// A part of the summary: the zones named by one of its `zones`.
struct ProfileGroup {
    /// What the summary calls it, such as "Physics".
    std::string_view name;
    /// The zone names it takes: a name as it is, such as `Lights`, or the beginning of names followed by a
    /// star, such as `teserra.physics*`; a star alone takes every zone. A zone goes to the first group, in
    /// the order given, that names it.
    std::span<const std::string_view> zones;
};

/// Whether `pattern` (a ProfileGroup::zones entry) names the zone `name`.
[[nodiscard]] bool profileZoneMatches(std::string_view pattern, std::string_view name) noexcept;

/// The name of the part of the frame in zones that no group takes.
inline constexpr std::string_view kProfileOtherName = "Other";
/// The name of the part of the frame outside every zone of the main thread: work that no zone measures.
inline constexpr std::string_view kProfileUnmeasuredName = "Not measured";

/// A part of a frame's time.
struct ProfileShare {
    /// The group's name, kProfileOtherName, kProfileUnmeasuredName or, on the GPU, the pass's zone name;
    /// views of string literals or of the profiler's name table, valid while it lives.
    std::string_view name;
    /// The time, in nanoseconds.
    u64 ns = 0;
};

/// The groups of the engine's own zones, for summarizeFrame(): sprites and tilemaps, lights, particles,
/// physics, audio, UI, assets, rendering and presenting, waiting for the display, and the game's own systems
/// (any system name outside "teserra."), in that order of matching.
[[nodiscard]] std::span<const ProfileGroup> defaultProfileGroups() noexcept;

/// Fills `shares` with the parts of `frame`'s time on its main thread (ProfileFrame::mainThread), largest
/// first: for each group the self time of the zones it takes (a zone's time minus that of the zones directly
/// inside it), then kProfileOtherName for the zones no group takes and kProfileUnmeasuredName for the time
/// outside the thread's outermost zones. Parts of no time are left out. They add up to the frame's duration.
/// `shares` keeps its memory between calls; `frame` is a frame of `profiler`'s history.
void summarizeFrame(const Profiler& profiler, const ProfileFrame& frame, std::span<const ProfileGroup> groups,
                    std::vector<ProfileShare>& shares);

/// Fills `shares` with the GPU's passes of `frame` (ProfileFrame::gpuZones at depth 0), by zone name, largest
/// first; empty when the GPU's times have not come or the backend has none.
void summarizeGpuFrame(const Profiler& profiler, const ProfileFrame& frame,
                       std::vector<ProfileShare>& shares);

} // namespace teserra
