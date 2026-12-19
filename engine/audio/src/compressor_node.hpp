#pragma once

// A bus's compressor (#833, part of #593): a miniaudio node that turns the sound down when it is loud. It is
// a feed-forward compressor: the loudest channel of a frame is measured, the part of it that is over the
// threshold is cut by the ratio, and the cut is smoothed with an attack and a release, so that the gain does
// not step. One gain for all channels, so the picture does not shift. Private to the audio module.

#include <teserra/core/types.hpp>

#include "miniaudio_config.hpp"

#include <atomic>

namespace teserra::audio::detail {

/// A node with one input and one output of `channels` channels. Its memory is linked into miniaudio's node
/// graph by address, so it must not move between init() and uninit().
struct CompressorNode {
    // First: miniaudio hands the callback a pointer to the base, which is this object's address.
    ma_node_base base{};
    u32 channels = 0;
    u32 sampleRate = 0;
    // How many decibels the sound is turned down now, 0 or more; only the audio thread writes it.
    f32 reduction = 0.0F;
    // Read by the audio thread and set by the main thread.
    std::atomic<f32> thresholdDb{0.0F};
    std::atomic<f32> ratio{1.0F};
    std::atomic<f32> attackSeconds{0.01F};
    std::atomic<f32> releaseSeconds{0.1F};
    std::atomic<f32> makeupDb{0.0F};
    bool ready = false;

    /// Makes the node in `graph` for a device of `rate` frames a second. Errors are miniaudio's.
    [[nodiscard]] ma_result init(ma_node_graph* graph, u32 channelCount, u32 rate,
                                 const ma_allocation_callbacks& callbacks);
    /// Takes the node out of the graph; nothing if it was not made.
    void uninit(const ma_allocation_callbacks& callbacks) noexcept;
};

} // namespace teserra::audio::detail
