#pragma once

// A bus's echo (#593): a miniaudio node that passes its input on and adds repeats of it. miniaudio's own
// ma_delay_node is not a mix of dry and wet (its wet gain scales everything it outputs), and a splitter node
// would be needed to keep the dry sound, so this node does the mix itself. Private to the audio module.

#include <teserra/core/types.hpp>

#include "miniaudio_config.hpp"

#include <atomic>

namespace teserra::audio::detail {

/// A node with one input and one output of `channels` channels. Each frame that goes in comes out as it is
/// and again after `delayFrames` frames, scaled by `wet`, and once more after another delay, `decay` as loud,
/// and so on. It keeps producing after its input went silent, so the last repeats die away. The memory of an
/// EchoNode is linked into miniaudio's node graph by address, so it must not move between init() and
/// uninit().
struct EchoNode {
    // First: miniaudio hands the callback a pointer to the base, which is this object's address.
    ma_node_base base{};
    // The repeats: `delayFrames` frames of `channels` samples, a ring that the cursor walks.
    f32* buffer = nullptr;
    u32 channels = 0;
    u32 delayFrames = 0;
    u32 cursor = 0;
    // Read by the audio thread and set by the main thread.
    std::atomic<f32> decay{0.0F};
    std::atomic<f32> wet{0.0F};
    bool ready = false;

    /// Makes the node in `graph`. `delayFrames` is at least 1. Errors are miniaudio's.
    [[nodiscard]] ma_result init(ma_node_graph* graph, u32 channelCount, u32 delay,
                                 const ma_allocation_callbacks& callbacks);
    /// Takes the node out of the graph and frees its memory; nothing if it was not made.
    void uninit(const ma_allocation_callbacks& callbacks) noexcept;
};

} // namespace teserra::audio::detail
