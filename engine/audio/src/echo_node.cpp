#include "echo_node.hpp"

namespace teserra::audio::detail {

namespace {

// The audio thread: mixes `frames` frames of input with the repeats and records the input for the next ones.
void processEcho(ma_node* node, const float** framesIn, ma_uint32* frameCountIn, float** framesOut,
                 ma_uint32* frameCountOut) {
    // The base is the first member, so the node is the EchoNode.
    auto* echo = reinterpret_cast<EchoNode*>(node); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    const f32 decay = echo->decay.load(std::memory_order_relaxed);
    const f32 wet = echo->wet.load(std::memory_order_relaxed);
    // No input at all while nothing is attached; fewer frames than asked for are silence after them.
    const float* input = framesIn != nullptr ? framesIn[0] : nullptr;
    const ma_uint32 inputFrames = input != nullptr && frameCountIn != nullptr ? *frameCountIn : 0;
    const ma_uint32 channels = echo->channels;
    float* output = framesOut[0];
    for (ma_uint32 frame = 0; frame < *frameCountOut; ++frame) {
        for (ma_uint32 channel = 0; channel < channels; ++channel) {
            const usize at = (static_cast<usize>(echo->cursor) * channels) + channel;
            const f32 dry =
                frame < inputFrames ? input[(static_cast<usize>(frame) * channels) + channel] : 0.0F;
            const f32 delayed = echo->buffer[at];
            output[(static_cast<usize>(frame) * channels) + channel] = dry + (wet * delayed);
            echo->buffer[at] = dry + (decay * delayed);
        }
        echo->cursor = (echo->cursor + 1) % echo->delayFrames;
    }
}

// One input and one output; keeps processing without input, for the tail.
ma_node_vtable echoVtable{
    processEcho,
    nullptr, // as many input frames as output frames
    1,           1, MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT,
};

} // namespace

ma_result EchoNode::init(ma_node_graph* graph, u32 channelCount, u32 delay,
                         const ma_allocation_callbacks& callbacks) {
    const usize samples = static_cast<usize>(channelCount) * delay;
    auto* memory = static_cast<f32*>(ma_calloc(samples * sizeof(f32), &callbacks));
    if (memory == nullptr) {
        return MA_OUT_OF_MEMORY;
    }
    channels = channelCount;
    delayFrames = delay;
    cursor = 0;
    buffer = memory;

    ma_node_config config = ma_node_config_init();
    config.vtable = &echoVtable;
    const ma_uint32 channelsOfBus = channelCount;
    config.pInputChannels = &channelsOfBus;
    config.pOutputChannels = &channelsOfBus;
    const ma_result result = ma_node_init(graph, &config, &callbacks, &base);
    if (result != MA_SUCCESS) {
        ma_free(buffer, &callbacks);
        buffer = nullptr;
        return result;
    }
    ready = true;
    return MA_SUCCESS;
}

void EchoNode::uninit(const ma_allocation_callbacks& callbacks) noexcept {
    if (!ready) {
        return;
    }
    ma_node_uninit(&base, &callbacks);
    ma_free(buffer, &callbacks);
    buffer = nullptr;
    ready = false;
}

} // namespace teserra::audio::detail
