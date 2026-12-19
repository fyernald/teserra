#pragma once

// A bus's reverb (#831, part of #593): a miniaudio node that passes its input on and adds a diffuse tail to
// it, the way a room does. It is the Freeverb of Jezar (public domain): eight feedback comb filters in
// parallel, whose sum goes through four all-pass filters in a row, for each channel, with the delays of the
// right channel a little longer so that the two differ. Private to the audio module.

#include <teserra/core/types.hpp>

#include "miniaudio_config.hpp"

#include <atomic>
#include <vector>

namespace teserra::audio::detail {

/// A node with one input and one output of `channels` channels: each frame that goes in comes out as it is,
/// plus the reverb of everything that went in, scaled by `wet`. It keeps producing after its input went
/// silent, so the tail dies away. The memory of a ReverbNode is linked into miniaudio's node graph by
/// address, so it must not move between init() and uninit().
struct ReverbNode {
    /// The comb filters of a channel.
    static constexpr u32 kCombs = 8;
    /// The all-pass filters of a channel.
    static constexpr u32 kAllPasses = 4;

    // One delay line, a ring that the cursor walks. A comb filter also keeps the low-passed last output of
    // its line, `store`.
    struct Line {
        f32* data = nullptr;
        u32 length = 0;
        u32 cursor = 0;
        f32 store = 0.0F;
    };

    // First: miniaudio hands the callback a pointer to the base, which is this object's address.
    ma_node_base base{};
    // The lines of every channel, the combs and then the all-passes of channel 0, then of channel 1, and so
    // on.
    std::vector<Line> lines;
    f32* memory = nullptr;
    u32 channels = 0;
    // Read by the audio thread and set by the main thread.
    std::atomic<f32> feedback{0.0F}; // of the combs: how long the tail lasts
    std::atomic<f32> damping{0.0F};  // of the combs: how much of their last output is kept, 0 to 1
    std::atomic<f32> wet{0.0F};
    bool ready = false;

    /// The comb feedback for a room size of 0 to 1: 0.7 to 0.98, so that no tail grows.
    [[nodiscard]] static f32 feedbackOf(f32 roomSize) noexcept;
    /// The share of the last output a comb keeps for a damping of 0 to 1: 0 to 0.4.
    [[nodiscard]] static f32 dampingOf(f32 damping) noexcept;

    /// Makes the node in `graph` for a device of `sampleRate`. Errors are miniaudio's.
    [[nodiscard]] ma_result init(ma_node_graph* graph, u32 channelCount, u32 sampleRate,
                                 const ma_allocation_callbacks& callbacks);
    /// Takes the node out of the graph and frees its memory; nothing if it was not made.
    void uninit(const ma_allocation_callbacks& callbacks) noexcept;
};

} // namespace teserra::audio::detail
