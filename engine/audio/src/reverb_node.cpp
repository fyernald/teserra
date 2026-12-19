#include "reverb_node.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace teserra::audio::detail {

namespace {

// The delays of Freeverb in frames at 44.1 kHz, and how much longer each channel's are than the one before.
constexpr std::array<u32, ReverbNode::kCombs> kCombTunings = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
constexpr std::array<u32, ReverbNode::kAllPasses> kAllPassTunings = {556, 441, 341, 225};
constexpr u32 kStereoSpread = 23;
constexpr f64 kTuningRate = 44'100.0;
// What goes into the combs, so that eight of them add up to about the level that came in, and what comes out
// to make the wet share a usable volume.
constexpr f32 kInputGain = 0.015F;
constexpr f32 kWetGain = 3.0F;
// The feedback of the all-pass filters.
constexpr f32 kAllPassFeedback = 0.5F;
// The comb feedback of a room of size 0 and of size 1.
constexpr f32 kSmallRoom = 0.7F;
constexpr f32 kRoomRange = 0.28F;
// The damping of 1.
constexpr f32 kMaxDamping = 0.4F;

// A tuning in frames for a device of `sampleRate`, and the channel's spread, at least 1.
u32 framesOf(u32 tuning, u32 channel, u32 sampleRate) {
    const f64 frames = static_cast<f64>(tuning + (channel * kStereoSpread)) * sampleRate / kTuningRate;
    return std::max(1U, static_cast<u32>(std::lround(frames)));
}

// The audio thread: mixes `frames` frames of input with their reverb.
void processReverb(ma_node* node, const float** framesIn, ma_uint32* frameCountIn, float** framesOut,
                   ma_uint32* frameCountOut) {
    // The base is the first member, so the node is the ReverbNode.
    auto* reverb = reinterpret_cast<ReverbNode*>(node); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    const f32 feedback = reverb->feedback.load(std::memory_order_relaxed);
    const f32 damping = reverb->damping.load(std::memory_order_relaxed);
    const f32 wet = reverb->wet.load(std::memory_order_relaxed) * kWetGain;
    // No input at all while nothing is attached; fewer frames than asked for are silence after them.
    const float* input = framesIn != nullptr ? framesIn[0] : nullptr;
    const ma_uint32 inputFrames = input != nullptr && frameCountIn != nullptr ? *frameCountIn : 0;
    const ma_uint32 channels = reverb->channels;
    float* output = framesOut[0];
    constexpr u32 kPerChannel = ReverbNode::kCombs + ReverbNode::kAllPasses;
    for (ma_uint32 frame = 0; frame < *frameCountOut; ++frame) {
        const usize base = static_cast<usize>(frame) * channels;
        f32 mono = 0.0F;
        if (frame < inputFrames) {
            for (ma_uint32 channel = 0; channel < channels; ++channel) {
                mono += input[base + channel];
            }
        }
        mono *= kInputGain;
        for (ma_uint32 channel = 0; channel < channels; ++channel) {
            ReverbNode::Line* lines = &reverb->lines[static_cast<usize>(channel) * kPerChannel];
            f32 sum = 0.0F;
            for (u32 comb = 0; comb < ReverbNode::kCombs; ++comb) {
                ReverbNode::Line& line = lines[comb];
                const f32 out = line.data[line.cursor];
                line.store = (out * (1.0F - damping)) + (line.store * damping);
                line.data[line.cursor] = mono + (line.store * feedback);
                line.cursor = line.cursor + 1 == line.length ? 0 : line.cursor + 1;
                sum += out;
            }
            for (u32 pass = 0; pass < ReverbNode::kAllPasses; ++pass) {
                ReverbNode::Line& line = lines[ReverbNode::kCombs + pass];
                const f32 buffered = line.data[line.cursor];
                const f32 out = buffered - sum;
                line.data[line.cursor] = sum + (buffered * kAllPassFeedback);
                line.cursor = line.cursor + 1 == line.length ? 0 : line.cursor + 1;
                sum = out;
            }
            const f32 dry = frame < inputFrames ? input[base + channel] : 0.0F;
            output[base + channel] = dry + (wet * sum);
        }
    }
}

// One input and one output; keeps processing without input, for the tail.
ma_node_vtable reverbVtable{
    processReverb,
    nullptr, // as many input frames as output frames
    1,
    1,
    MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT,
};

} // namespace

f32 ReverbNode::feedbackOf(f32 roomSize) noexcept {
    return kSmallRoom + (kRoomRange * std::min(std::max(roomSize, 0.0F), 1.0F));
}

f32 ReverbNode::dampingOf(f32 damping) noexcept {
    return kMaxDamping * std::min(std::max(damping, 0.0F), 1.0F);
}

ma_result ReverbNode::init(ma_node_graph* graph, u32 channelCount, u32 sampleRate,
                           const ma_allocation_callbacks& callbacks) {
    usize samples = 0;
    lines.assign(static_cast<usize>(channelCount) * (kCombs + kAllPasses), Line{});
    for (u32 channel = 0; channel < channelCount; ++channel) {
        for (u32 index = 0; index < kCombs + kAllPasses; ++index) {
            const u32 tuning = index < kCombs ? kCombTunings[index] : kAllPassTunings[index - kCombs];
            const u32 length = framesOf(tuning, channel, sampleRate);
            lines[(static_cast<usize>(channel) * (kCombs + kAllPasses)) + index].length = length;
            samples += length;
        }
    }
    auto* allocated = static_cast<f32*>(ma_calloc(samples * sizeof(f32), &callbacks));
    if (allocated == nullptr) {
        lines.clear();
        return MA_OUT_OF_MEMORY;
    }
    memory = allocated;
    f32* next = memory;
    for (Line& line : lines) {
        line.data = next;
        next += line.length;
    }
    channels = channelCount;

    ma_node_config config = ma_node_config_init();
    config.vtable = &reverbVtable;
    const ma_uint32 channelsOfBus = channelCount;
    config.pInputChannels = &channelsOfBus;
    config.pOutputChannels = &channelsOfBus;
    const ma_result result = ma_node_init(graph, &config, &callbacks, &base);
    if (result != MA_SUCCESS) {
        ma_free(memory, &callbacks);
        memory = nullptr;
        lines.clear();
        return result;
    }
    ready = true;
    return MA_SUCCESS;
}

void ReverbNode::uninit(const ma_allocation_callbacks& callbacks) noexcept {
    if (!ready) {
        return;
    }
    ma_node_uninit(&base, &callbacks);
    ma_free(memory, &callbacks);
    memory = nullptr;
    lines.clear();
    ready = false;
}

} // namespace teserra::audio::detail
