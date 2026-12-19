#include "compressor_node.hpp"

#include <algorithm>
#include <cmath>

namespace teserra::audio::detail {

namespace {

// A level under this is silence, so the logarithm of it is finite (-200 dB).
constexpr f32 kSilence = 1.0e-10F;

// The coefficient of a one-pole smoother that closes the distance to its target in about `seconds`: 63 % of
// it after that time. A time of 0 jumps at once.
f32 coefficientOf(f32 seconds, u32 sampleRate) {
    return seconds > 0.0F ? 1.0F - std::exp(-1.0F / (seconds * static_cast<f32>(sampleRate))) : 1.0F;
}

// The audio thread: measures each frame, smooths the reduction and scales the frame.
void processCompressor(ma_node* node, const float** framesIn, ma_uint32* frameCountIn, float** framesOut,
                       ma_uint32* frameCountOut) {
    // The base is the first member, so the node is the CompressorNode.
    auto* compressor =
        reinterpret_cast<CompressorNode*>(node); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    const f32 threshold = compressor->thresholdDb.load(std::memory_order_relaxed);
    const f32 ratio = std::max(1.0F, compressor->ratio.load(std::memory_order_relaxed));
    const f32 makeup = compressor->makeupDb.load(std::memory_order_relaxed);
    const f32 attack =
        coefficientOf(compressor->attackSeconds.load(std::memory_order_relaxed), compressor->sampleRate);
    const f32 release =
        coefficientOf(compressor->releaseSeconds.load(std::memory_order_relaxed), compressor->sampleRate);
    // The share of the part over the threshold that is cut.
    const f32 cut = 1.0F - (1.0F / ratio);
    // No input at all while nothing is attached; fewer frames than asked for are silence after them.
    const float* input = framesIn != nullptr ? framesIn[0] : nullptr;
    const ma_uint32 inputFrames = input != nullptr && frameCountIn != nullptr ? *frameCountIn : 0;
    const ma_uint32 channels = compressor->channels;
    float* output = framesOut[0];
    f32 reduction = compressor->reduction;
    for (ma_uint32 frame = 0; frame < *frameCountOut; ++frame) {
        const usize base = static_cast<usize>(frame) * channels;
        f32 peak = 0.0F;
        if (frame < inputFrames) {
            for (ma_uint32 channel = 0; channel < channels; ++channel) {
                peak = std::max(peak, std::abs(input[base + channel]));
            }
        }
        const f32 levelDb = 20.0F * std::log10(std::max(peak, kSilence));
        const f32 target = std::max(0.0F, levelDb - threshold) * cut;
        reduction += (target - reduction) * (target > reduction ? attack : release);
        const f32 gain = std::pow(10.0F, (makeup - reduction) / 20.0F);
        for (ma_uint32 channel = 0; channel < channels; ++channel) {
            output[base + channel] = frame < inputFrames ? input[base + channel] * gain : 0.0F;
        }
    }
    compressor->reduction = reduction;
}

// One input and one output; keeps processing without input, so that the reduction lets go while it is quiet.
ma_node_vtable compressorVtable{
    processCompressor,
    nullptr, // as many input frames as output frames
    1,
    1,
    MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT,
};

} // namespace

ma_result CompressorNode::init(ma_node_graph* graph, u32 channelCount, u32 rate,
                               const ma_allocation_callbacks& callbacks) {
    channels = channelCount;
    sampleRate = rate;
    reduction = 0.0F;
    ma_node_config config = ma_node_config_init();
    config.vtable = &compressorVtable;
    const ma_uint32 channelsOfBus = channelCount;
    config.pInputChannels = &channelsOfBus;
    config.pOutputChannels = &channelsOfBus;
    const ma_result result = ma_node_init(graph, &config, &callbacks, &base);
    ready = result == MA_SUCCESS;
    return result;
}

void CompressorNode::uninit(const ma_allocation_callbacks& callbacks) noexcept {
    if (!ready) {
        return;
    }
    ma_node_uninit(&base, &callbacks);
    ready = false;
}

} // namespace teserra::audio::detail
