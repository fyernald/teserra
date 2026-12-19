#include <teserra/audio/audio_engine.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/handle_pool.hpp>
#include <teserra/core/log.hpp>

#include "compressor_node.hpp"
#include "decoder.hpp"
#include "disk_stream.hpp"
#include "echo_node.hpp"
#include "miniaudio_config.hpp"
#include "reverb_node.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace teserra::audio {

namespace {

using detail::kMaxSampleRate;
using detail::kMinSampleRate;
constexpr u32 kMaxVoiceLimit = 4'096;
// The range of AudioEngineConfig::streamBufferMilliseconds.
constexpr u32 kMinStreamBuffer = 50;
constexpr u32 kMaxStreamBuffer = 10'000;
// The streaming thread tops the buffers up this many times per buffer length.
constexpr u32 kStreamFillsPerBuffer = 4;

// miniaudio's log, in the engine's; its information (the backend and device it opened) as debug messages.
// Called on the main thread and on the audio thread.
void logMessage(void* /*userData*/, ma_uint32 level, const char* message) {
    std::string_view text{message};
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    switch (level) {
        // Its errors are warnings: those that matter come back as results, which the engine reports itself,
        // and a machine without a sound device logs several while miniaudio tries its backends.
        case MA_LOG_LEVEL_ERROR:
            TESERRA_LOG_WARN(LogCategory::Audio, "miniaudio: {}", text);
            break;
        case MA_LOG_LEVEL_WARNING:
            TESERRA_LOG_DEBUG(LogCategory::Audio, "miniaudio: {}", text);
            break;
        case MA_LOG_LEVEL_INFO:
            TESERRA_LOG_DEBUG(LogCategory::Audio, "miniaudio: {}", text);
            break;
        default:
            break;
    }
}

} // namespace

// A voice slot. Its miniaudio objects are linked into the engine's node graph by address, so slots live in
// a fixed array and never move.
struct Voice {
    // The data source: the samples of a decoded clip, a decoder of a clip streamed from memory, or the stream
    // of a clip streamed from disk.
    ma_audio_buffer_ref buffer{};
    ma_decoder decoder{};
    bool streamed = false;
    std::unique_ptr<detail::DiskStream> disk;
    ma_sound sound{};
    // Keeps the clip's data alive while the audio thread reads it.
    std::shared_ptr<const ClipData> data;
    VoiceHandle handle;
    // What a new voice compares to take this one's place: the priority, then the order of starting.
    u8 priority = 0;
    u64 order = 0;
    Bus bus = Bus::Effects;
};

struct AudioEngine::Impl {
    struct BusState {
        ma_sound_group group{};
        bool groupReady = false;
        f32 volume = 1.0F;
        bool muted = false;
        // The filters (#773): their cutoffs in Hz, 0 for off, and their nodes, made when first asked for.
        f32 lowPass = 0.0F;
        f32 highPass = 0.0F;
        ma_lpf_node lowPassNode{};
        ma_hpf_node highPassNode{};
        bool lowPassReady = false;
        bool highPassReady = false;
        // The echo: its delay in seconds (0 for off), decay and wet share, and its node, made when first
        // asked for with the delay in frames it was made with.
        f32 echoDelay = 0.0F;
        f32 echoDecay = 0.0F;
        f32 echoWet = 0.0F;
        detail::EchoNode echoNode{};
        // The reverb (#831): its room size, damping and wet share (a wet share of 0 is off), and its node,
        // made when first asked for.
        f32 reverbRoom = 0.0F;
        f32 reverbDamping = 0.0F;
        f32 reverbWet = 0.0F;
        detail::ReverbNode reverbNode{};
        // The compressor (#833): its settings (a ratio of 1 is off) and its node, made when first asked for.
        CompressorSettings compressor{};
        detail::CompressorNode compressorNode{};
    };

    Impl(u32 maxVoices, u32 bufferMilliseconds)
        // NOLINTNEXTLINE(modernize-avoid-c-arrays): see `voices`
        : voices(std::make_unique<Voice[]>(maxVoices)),
          voiceCapacity(maxVoices),
          streamBufferMilliseconds(bufferMilliseconds) {
        streams.reserve(maxVoices);
        freeVoices.reserve(maxVoices);
        for (u32 index = maxVoices; index > 0; --index) {
            freeVoices.push_back(index - 1);
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() {
        stopStreaming();
        const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
        // The filters and the groups of the buses.
        for (BusState& bus : buses) {
            if (bus.lowPassReady) {
                ma_lpf_node_uninit(&bus.lowPassNode, &callbacks);
            }
            if (bus.highPassReady) {
                ma_hpf_node_uninit(&bus.highPassNode, &callbacks);
            }
            bus.echoNode.uninit(callbacks);
            bus.reverbNode.uninit(callbacks);
            bus.compressorNode.uninit(callbacks);
            if (bus.groupReady) {
                ma_sound_group_uninit(&bus.group);
            }
        }
        if (engineReady) {
            ma_engine_uninit(&engine);
        }
        if (logReady) {
            ma_log_uninit(&log);
        }
    }

    [[nodiscard]] Voice* find(VoiceHandle handle) {
        const u32* index = handles.tryGet(handle);
        return index != nullptr ? &voices[*index] : nullptr;
    }

    [[nodiscard]] const Voice* find(VoiceHandle handle) const {
        const u32* index = handles.tryGet(handle);
        return index != nullptr ? &voices[*index] : nullptr;
    }

    // How many voices of `data` are playing.
    [[nodiscard]] u32 instances(const ClipData* data) const {
        u32 count = 0;
        for (u32 index = 0; index < voiceCapacity; ++index) {
            const Voice& voice = voices[index];
            if (!voice.handle.isNull() && voice.data.get() == data &&
                ma_sound_at_end(&voice.sound) == MA_FALSE) {
                ++count;
            }
        }
        return count;
    }

    // The least important voice, the oldest of those; nullptr without any.
    [[nodiscard]] Voice* weakest() {
        Voice* found = nullptr;
        for (u32 index = 0; index < voiceCapacity; ++index) {
            Voice& voice = voices[index];
            if (!voice.handle.isNull() &&
                (found == nullptr || voice.priority < found->priority ||
                 (voice.priority == found->priority && voice.order < found->order))) {
                found = &voice;
            }
        }
        return found;
    }

    // `value` moved by up to `share` of itself either way; xorshift32, drawn only when there is a share.
    [[nodiscard]] f32 varied(f32 value, f32 share) {
        if (!(share > 0.0F)) {
            return value;
        }
        random ^= random << 13U;
        random ^= random >> 17U;
        random ^= random << 5U;
        const f32 unit = static_cast<f32>(random >> 8U) / static_cast<f32>(1U << 24U);
        return value * (1.0F + (((unit * 2.0F) - 1.0F) * share));
    }

    // Uninitializes the voice's sound, which detaches it from the graph before the audio thread can read it
    // again, then frees its slot and its hold on the clip's data.
    void release(Voice& voice) {
        ma_sound_uninit(&voice.sound);
        releaseSource(voice);
        const u32 index = handles.get(voice.handle);
        handles.destroy(voice.handle);
        voice.handle = {};
        freeVoices.push_back(index);
        warnedFull = false;
    }

    // Opens the voice's data source for `clip`; a voice of a clip streamed from disk starts with a full
    // buffer, decoded here.
    Result<void> openSource(Voice& voice, const AudioClip& clip, bool loop) {
        const ClipData& data = *clip.data();
        if (data.file != nullptr) {
            TESERRA_TRY_ASSIGN(voice.disk,
                               detail::DiskStream::open({.file = data.file,
                                                         .loopStart = clip.loopStart(),
                                                         .loop = loop,
                                                         .bufferMilliseconds = streamBufferMilliseconds,
                                                         .underrunFrames = &underrunFrames}));
            return {};
        }
        voice.streamed = !data.encoded.empty();
        if (!voice.streamed) {
            ma_audio_buffer_ref_init(ma_format_f32, data.channels, data.samples.data(), data.frameCount,
                                     &voice.buffer);
            voice.buffer.sampleRate = data.sampleRate;
        } else {
            ma_decoder_config config = ma_decoder_config_init(ma_format_f32, data.channels, data.sampleRate);
            config.allocationCallbacks = detail::allocationCallbacks();
            const ma_result result =
                ma_decoder_init_memory(data.encoded.data(), data.encoded.size(), &config, &voice.decoder);
            if (result != MA_SUCCESS) {
                voice.streamed = false;
                return fail(ErrorCode::InvalidData, Module::Audio, "could not decode a streamed clip: {}",
                            ma_result_description(result));
            }
        }
        if (clip.loopStart() != 0) {
            // The rest of the clip loops: from the loop start to its end.
            ma_data_source_set_loop_point_in_pcm_frames(source(voice), clip.loopStart(), ~ma_uint64{0});
        }
        return {};
    }

    void releaseSource(Voice& voice) {
        if (voice.disk != nullptr) {
            // Out of the streaming thread's hands before it goes.
            {
                const std::scoped_lock lock(streamMutex);
                std::erase(streams, voice.disk.get());
            }
            voice.disk.reset();
        } else if (voice.streamed) {
            ma_decoder_uninit(&voice.decoder);
        } else {
            ma_audio_buffer_ref_uninit(&voice.buffer);
        }
        voice.streamed = false;
        voice.data.reset();
    }

    [[nodiscard]] static ma_data_source* source(Voice& voice) {
        if (voice.disk != nullptr) {
            return voice.disk->source();
        }
        return voice.streamed ? static_cast<ma_data_source*>(&voice.decoder)
                              : static_cast<ma_data_source*>(&voice.buffer);
    }

    // Hands a voice's disk stream to the streaming thread; the vector has room for every voice.
    void addStream(detail::DiskStream& stream) {
        const std::scoped_lock lock(streamMutex);
        streams.push_back(&stream);
    }

    // Tops up the buffer of every voice streamed from disk.
    void fillStreams() {
        const std::scoped_lock lock(streamMutex);
        for (detail::DiskStream* stream : streams) {
            stream->fill();
        }
    }

    // The streaming thread of a device output: fills the buffers several times per buffer length until the
    // engine stops it. It holds the lock while it fills, so a voice cannot go while its stream is read.
    void startStreaming() {
        const auto period = std::chrono::milliseconds(streamBufferMilliseconds / kStreamFillsPerBuffer);
        streamThread = std::thread([this, period] {
            std::unique_lock lock(streamMutex);
            while (!stopping) {
                for (detail::DiskStream* stream : streams) {
                    stream->fill();
                }
                streamWake.wait_for(lock, period, [this] { return stopping; });
            }
        });
    }

    void stopStreaming() {
        if (!streamThread.joinable()) {
            return;
        }
        {
            const std::scoped_lock lock(streamMutex);
            stopping = true;
        }
        streamWake.notify_one();
        streamThread.join();
    }

    // Applies a bus's volume and mute to miniaudio: the engine's master volume for Master, a group otherwise.
    void applyBus(Bus bus) {
        BusState& state = buses[static_cast<usize>(bus)];
        const f32 gain = state.muted ? 0.0F : state.volume;
        if (bus == Bus::Master) {
            ma_engine_set_volume(&engine, gain);
        } else {
            ma_sound_group_set_volume(&state.group, gain);
        }
    }

    // The group that voices of `bus` play into; nullptr for Master: the engine's endpoint.
    [[nodiscard]] ma_sound_group* group(Bus bus) {
        return bus == Bus::Master ? nullptr : &buses[static_cast<usize>(bus)].group;
    }

    // Connects a bus's group to its destination through the effects that are on: the compressor, the echo,
    // then the reverb, then the high-pass, then the low-pass. An effect that is off is left out of the path,
    // so a bus without effects costs nothing.
    void route(Bus bus) {
        BusState& state = buses[static_cast<usize>(bus)];
        ma_node* head = ma_engine_get_endpoint(&engine);
        if (state.lowPassReady) {
            if (state.lowPass > 0.0F) {
                attach(&state.lowPassNode, 0, head);
                head = &state.lowPassNode;
            } else {
                ma_node_detach_output_bus(&state.lowPassNode, 0);
            }
        }
        if (state.highPassReady) {
            if (state.highPass > 0.0F) {
                attach(&state.highPassNode, 0, head);
                head = &state.highPassNode;
            } else {
                ma_node_detach_output_bus(&state.highPassNode, 0);
            }
        }
        if (state.reverbNode.ready) {
            if (state.reverbWet > 0.0F) {
                attach(&state.reverbNode.base, 0, head);
                head = &state.reverbNode.base;
            } else {
                ma_node_detach_output_bus(&state.reverbNode.base, 0);
            }
        }
        if (state.echoNode.ready) {
            if (state.echoDelay > 0.0F) {
                attach(&state.echoNode.base, 0, head);
                head = &state.echoNode.base;
            } else {
                ma_node_detach_output_bus(&state.echoNode.base, 0);
            }
        }
        if (state.compressorNode.ready) {
            if (state.compressor.ratio > 1.0F) {
                attach(&state.compressorNode.base, 0, head);
                head = &state.compressorNode.base;
            } else {
                ma_node_detach_output_bus(&state.compressorNode.base, 0);
            }
        }
        attach(&state.group, 0, head);
    }

    // Connects output bus `outputBus` of `from` to the input of `to`.
    static void attach(ma_node* from, ma_uint32 outputBus, ma_node* to) {
        const ma_result result = ma_node_attach_output_bus(from, outputBus, to, 0);
        TESERRA_ASSERT(result == MA_SUCCESS, "could not connect audio nodes: {}",
                       ma_result_description(result));
    }

    // Sets the cutoff of a bus's low-pass (`low`) or high-pass filter; 0 or less takes it out of the path.
    void setFilter(Bus bus, bool low, f32 cutoffHz) {
        TESERRA_ASSERT(bus != Bus::Master, "Master has no filter: filter Music and Effects");
        BusState& state = buses[static_cast<usize>(bus)];
        const f32 limit = static_cast<f32>(ma_engine_get_sample_rate(&engine)) * 0.45F;
        const f32 hz = cutoffHz > 0.0F ? std::clamp(cutoffHz, kMinCutoffHz, limit) : 0.0F;
        (low ? state.lowPass : state.highPass) = hz;
        if (hz > 0.0F) {
            ensureFilter(state, low, hz);
        }
        route(bus);
    }

    static constexpr f32 kMinEchoSeconds = 0.001F;
    static constexpr f32 kMaxEchoSeconds = 2.0F;
    static constexpr f32 kMaxEchoDecay = 0.95F;

    // Sets a bus's echo, kept in range; a delay of 0 or less, or no wet share, takes it out of the path.
    void setEcho(Bus bus, f32 delaySeconds, f32 decay, f32 wet) {
        TESERRA_ASSERT(bus != Bus::Master, "Master has no echo: echo Music and Effects");
        BusState& state = buses[static_cast<usize>(bus)];
        wet = std::clamp(wet, 0.0F, 1.0F);
        decay = std::clamp(decay, 0.0F, kMaxEchoDecay);
        const bool on = delaySeconds > 0.0F && wet > 0.0F;
        state.echoDelay = on ? std::clamp(delaySeconds, kMinEchoSeconds, kMaxEchoSeconds) : 0.0F;
        state.echoDecay = decay;
        state.echoWet = wet;
        if (on) {
            ensureEcho(state);
            state.echoNode.decay.store(state.echoDecay, std::memory_order_relaxed);
            state.echoNode.wet.store(state.echoWet, std::memory_order_relaxed);
        }
        route(bus);
    }

    // Makes the echo node the first time it is asked for, and again when its delay changes: the delay is the
    // size of the node's buffer.
    void ensureEcho(BusState& state) {
        const ma_uint32 rate = ma_engine_get_sample_rate(&engine);
        const auto frames = static_cast<u32>(std::lround(static_cast<f64>(state.echoDelay) * rate));
        if (state.echoNode.ready && state.echoNode.delayFrames == frames) {
            return;
        }
        const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
        state.echoNode.uninit(callbacks);
        const ma_result result =
            state.echoNode.init(&engine.nodeGraph, ma_engine_get_channels(&engine), frames, callbacks);
        if (result != MA_SUCCESS) {
            TESERRA_LOG_ERROR(LogCategory::Audio, "Could not set an echo: {}", ma_result_description(result));
            state.echoDelay = 0.0F;
        }
    }

    // Sets a bus's reverb, kept in range; a wet share of 0 takes it out of the path.
    void setReverb(Bus bus, f32 roomSize, f32 damping, f32 wet) {
        TESERRA_ASSERT(bus != Bus::Master, "Master has no reverb: reverb Music and Effects");
        BusState& state = buses[static_cast<usize>(bus)];
        state.reverbRoom = std::clamp(roomSize, 0.0F, 1.0F);
        state.reverbDamping = std::clamp(damping, 0.0F, 1.0F);
        state.reverbWet = std::clamp(wet, 0.0F, 1.0F);
        if (state.reverbWet > 0.0F) {
            ensureReverb(state);
        }
        if (state.reverbNode.ready) {
            state.reverbNode.feedback.store(detail::ReverbNode::feedbackOf(state.reverbRoom),
                                            std::memory_order_relaxed);
            state.reverbNode.damping.store(detail::ReverbNode::dampingOf(state.reverbDamping),
                                           std::memory_order_relaxed);
            state.reverbNode.wet.store(state.reverbWet, std::memory_order_relaxed);
        }
        route(bus);
    }

    // Sets a bus's compressor, kept in range; a ratio of 1 or less takes it out of the path.
    void setCompressor(Bus bus, const CompressorSettings& settings) {
        TESERRA_ASSERT(bus != Bus::Master, "Master has no compressor: compress Music and Effects");
        BusState& state = buses[static_cast<usize>(bus)];
        CompressorSettings kept{
            .thresholdDb = std::clamp(settings.thresholdDb, -60.0F, 0.0F),
            .ratio = std::clamp(settings.ratio, 1.0F, 20.0F),
            .attackSeconds = std::clamp(settings.attackSeconds, 0.0F, 1.0F),
            .releaseSeconds = std::clamp(settings.releaseSeconds, 0.001F, 5.0F),
            .makeupDb = std::clamp(settings.makeupDb, -24.0F, 24.0F),
        };
        state.compressor = kept;
        if (kept.ratio > 1.0F) {
            ensureCompressor(state);
        }
        if (state.compressorNode.ready) {
            detail::CompressorNode& node = state.compressorNode;
            node.thresholdDb.store(kept.thresholdDb, std::memory_order_relaxed);
            node.ratio.store(kept.ratio, std::memory_order_relaxed);
            node.attackSeconds.store(kept.attackSeconds, std::memory_order_relaxed);
            node.releaseSeconds.store(kept.releaseSeconds, std::memory_order_relaxed);
            node.makeupDb.store(kept.makeupDb, std::memory_order_relaxed);
        }
        route(bus);
    }

    // Makes the compressor node the first time it is asked for.
    void ensureCompressor(BusState& state) {
        if (state.compressorNode.ready) {
            return;
        }
        const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
        const ma_result result = state.compressorNode.init(&engine.nodeGraph, ma_engine_get_channels(&engine),
                                                           ma_engine_get_sample_rate(&engine), callbacks);
        if (result != MA_SUCCESS) {
            TESERRA_LOG_ERROR(LogCategory::Audio, "Could not set a compressor: {}",
                              ma_result_description(result));
            state.compressor.ratio = 1.0F;
        }
    }

    // Makes the reverb node the first time it is asked for. Its lines depend on the sample rate only, so it
    // is made once.
    void ensureReverb(BusState& state) {
        if (state.reverbNode.ready) {
            return;
        }
        const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
        const ma_result result = state.reverbNode.init(&engine.nodeGraph, ma_engine_get_channels(&engine),
                                                       ma_engine_get_sample_rate(&engine), callbacks);
        if (result != MA_SUCCESS) {
            TESERRA_LOG_ERROR(LogCategory::Audio, "Could not set a reverb: {}",
                              ma_result_description(result));
            state.reverbWet = 0.0F;
        }
    }

    static constexpr f32 kMinCutoffHz = 20.0F;
    static constexpr ma_uint32 kFilterOrder = 4;

    // Makes the node of a filter the first time it is asked for, and changes its cutoff after that (miniaudio
    // allows it while the node is processing).
    void ensureFilter(BusState& state, bool low, f32 hz) {
        const ma_uint32 channels = ma_engine_get_channels(&engine);
        const ma_uint32 rate = ma_engine_get_sample_rate(&engine);
        const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
        ma_result result = MA_SUCCESS;
        if (low) {
            if (state.lowPassReady) {
                const ma_lpf_config config =
                    ma_lpf_config_init(ma_format_f32, channels, rate, static_cast<double>(hz), kFilterOrder);
                result = ma_lpf_node_reinit(&config, &state.lowPassNode);
            } else {
                const ma_lpf_node_config config =
                    ma_lpf_node_config_init(channels, rate, static_cast<double>(hz), kFilterOrder);
                result = ma_lpf_node_init(&engine.nodeGraph, &config, &callbacks, &state.lowPassNode);
                state.lowPassReady = result == MA_SUCCESS;
            }
        } else if (state.highPassReady) {
            const ma_hpf_config config =
                ma_hpf_config_init(ma_format_f32, channels, rate, static_cast<double>(hz), kFilterOrder);
            result = ma_hpf_node_reinit(&config, &state.highPassNode);
        } else {
            const ma_hpf_node_config config =
                ma_hpf_node_config_init(channels, rate, static_cast<double>(hz), kFilterOrder);
            result = ma_hpf_node_init(&engine.nodeGraph, &config, &callbacks, &state.highPassNode);
            state.highPassReady = result == MA_SUCCESS;
        }
        if (result != MA_SUCCESS) {
            TESERRA_LOG_ERROR(LogCategory::Audio, "Could not set a {}-pass filter: {}", low ? "low" : "high",
                              ma_result_description(result));
            (low ? state.lowPass : state.highPass) = 0.0F;
        }
    }

    ma_log log{};
    bool logReady = false;
    ma_engine engine{};
    bool engineReady = false;
    // An array of a size fixed at run time, which a std::vector would not guarantee: voices never move.
    std::unique_ptr<Voice[]> voices; // NOLINT(modernize-avoid-c-arrays)
    u32 voiceCapacity;
    // Indices of free slots of `voices`, the next one last.
    std::vector<u32> freeVoices;
    // A voice's handle refers to its slot index.
    HandlePool<u32, VoiceTag> handles;
    // Whether the "every voice is busy" warning was logged since a voice was last freed.
    bool warnedFull = false;
    // Voices started so far, which orders them by age.
    u64 started = 0;
    // When each clip was last started, in mixed frames, for PlayParams::minInterval. A clip's data keeps its
    // address while anything holds it; one released and replaced at the same address waits at most once.
    std::unordered_map<const ClipData*, u64> lastStart;
    // The state of the variation sequence; never 0.
    u32 random = 1;
    // Declared after the engine, so the groups are uninitialized first (~Impl does it explicitly).
    std::array<BusState, kBusCount> buses{};

    // Clips streamed from disk (ADR-0040): the voices' streams that the streaming thread fills, guarded by
    // streamMutex, and the frames of silence played when one fell behind.
    u32 streamBufferMilliseconds;
    std::mutex streamMutex;
    std::vector<detail::DiskStream*> streams;
    std::condition_variable streamWake;
    bool stopping = false;
    std::thread streamThread;
    std::atomic<u64> underrunFrames{0};
};

Result<std::unique_ptr<AudioEngine>> AudioEngine::create(const AudioEngineConfig& config) {
    if (config.channels == 0 || config.channels > AudioClip::kMaxChannels) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "an audio engine mixes 1 or 2 channels, not {}", config.channels);
    }
    if (config.sampleRate < kMinSampleRate || config.sampleRate > kMaxSampleRate) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "an audio engine's sample rate is {} Hz to {} Hz, not {} Hz", kMinSampleRate,
                    kMaxSampleRate, config.sampleRate);
    }
    if (config.maxVoices == 0 || config.maxVoices > kMaxVoiceLimit) {
        return fail(ErrorCode::InvalidArgument, Module::Audio, "an audio engine has 1 to {} voices, not {}",
                    kMaxVoiceLimit, config.maxVoices);
    }
    if (config.streamBufferMilliseconds < kMinStreamBuffer ||
        config.streamBufferMilliseconds > kMaxStreamBuffer) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "an audio engine's stream buffer is {} ms to {} ms, not {} ms", kMinStreamBuffer,
                    kMaxStreamBuffer, config.streamBufferMilliseconds);
    }

    auto impl = std::make_unique<Impl>(config.maxVoices, config.streamBufferMilliseconds);
    impl->random = config.seed != 0 ? config.seed : 1U;
    const ma_allocation_callbacks callbacks = detail::allocationCallbacks();
    if (ma_log_init(&callbacks, &impl->log) != MA_SUCCESS) {
        return fail(ErrorCode::Internal, Module::Audio, "could not create miniaudio's log");
    }
    impl->logReady = true;
    ma_log_register_callback(&impl->log, ma_log_callback_init(logMessage, nullptr));

    ma_engine_config engineConfig = ma_engine_config_init();
    engineConfig.pLog = &impl->log;
    engineConfig.listenerCount = 1;
    engineConfig.channels = config.channels;
    engineConfig.sampleRate = config.sampleRate;
    engineConfig.allocationCallbacks = callbacks;
    engineConfig.noDevice = config.output == Output::Offline ? MA_TRUE : MA_FALSE;
    const ma_result result = ma_engine_init(&engineConfig, &impl->engine);
    if (result != MA_SUCCESS) {
        return fail(config.output == Output::Device ? ErrorCode::DeviceFailure : ErrorCode::Internal,
                    Module::Audio, "could not {}: {}",
                    config.output == Output::Device ? "open the sound device" : "create the offline mix",
                    ma_result_description(result));
    }
    impl->engineReady = true;
    for (const Bus bus : {Bus::Music, Bus::Effects}) {
        Impl::BusState& state = impl->buses[static_cast<usize>(bus)];
        const ma_result groupResult = ma_sound_group_init(&impl->engine, 0, nullptr, &state.group);
        if (groupResult != MA_SUCCESS) {
            return fail(ErrorCode::Internal, Module::Audio, "could not create the {} bus: {}", busName(bus),
                        ma_result_description(groupResult));
        }
        state.groupReady = true;
    }
    if (config.output == Output::Device) {
        impl->startStreaming();
        const ma_device* device = ma_engine_get_device(&impl->engine);
        TESERRA_LOG_INFO(
            LogCategory::Audio, "Opened the sound device '{}': {} Hz, {} channels, mixed at {} Hz",
            device->playback.name, device->sampleRate, device->playback.channels, config.sampleRate);
    }
    return std::unique_ptr<AudioEngine>(new AudioEngine(std::move(impl), config));
}

AudioEngine::AudioEngine(std::unique_ptr<Impl> impl, const AudioEngineConfig& config) noexcept
    : m_impl(std::move(impl)),
      m_output(config.output),
      m_sampleRate(config.sampleRate),
      m_channels(config.channels) {
}

// stopAll() cannot allocate: the free list has room for every voice (Impl's constructor).
AudioEngine::~AudioEngine() { // NOLINT(bugprone-exception-escape)
    stopAll();
}

u32 AudioEngine::maxVoices() const noexcept {
    return m_impl->voiceCapacity;
}

u32 AudioEngine::voiceCount() const noexcept {
    return m_impl->voiceCapacity - static_cast<u32>(m_impl->freeVoices.size());
}

std::vector<VoiceInfo> AudioEngine::voices() const {
    std::vector<VoiceInfo> infos;
    infos.reserve(voiceCount());
    for (u32 index = 0; index < m_impl->voiceCapacity; ++index) {
        const Voice& voice = m_impl->voices[index];
        if (voice.handle.isNull() || ma_sound_at_end(&voice.sound) == MA_TRUE) {
            continue;
        }
        VoiceInfo info{.handle = voice.handle,
                       .bus = voice.bus,
                       .volume = ma_sound_get_volume(&voice.sound),
                       .pitch = ma_sound_get_pitch(&voice.sound),
                       .priority = voice.priority,
                       .loop = ma_sound_is_looping(&voice.sound) == MA_TRUE,
                       .spatial = ma_sound_is_spatialization_enabled(&voice.sound) == MA_TRUE};
        f32 seconds = 0.0F;
        f32 length = 0.0F;
        info.seconds = ma_sound_get_cursor_in_seconds(&voice.sound, &seconds) == MA_SUCCESS ? seconds : 0.0F;
        info.length = ma_sound_get_length_in_seconds(&voice.sound, &length) == MA_SUCCESS ? length : 0.0F;
        infos.push_back(info);
    }
    std::ranges::sort(infos, {}, [&](const VoiceInfo& info) { return m_impl->find(info.handle)->order; });
    return infos;
}

VoiceHandle AudioEngine::play(const AudioClip& clip, const PlayParams& params) {
    TESERRA_ASSERT(std::this_thread::get_id() == m_owner,
                   "AudioEngine::play() only on the thread that created the engine, not from a job");
    TESERRA_ASSERT(params.pitch > 0.0F, "a voice's pitch is greater than 0, not {}", params.pitch);
    if (clip.isEmpty()) {
        return {};
    }
    Impl& impl = *m_impl;
    const std::shared_ptr<const ClipData>& data = clip.data();
    const u64 now = ma_engine_get_time_in_pcm_frames(&impl.engine);
    const auto last = impl.lastStart.find(data.get());
    if (params.minInterval > 0.0F && last != impl.lastStart.end() &&
        static_cast<f64>(now - std::min(now, last->second)) <
            static_cast<f64>(params.minInterval) * static_cast<f64>(m_sampleRate)) {
        return {};
    }
    if (params.maxInstances > 0 && impl.instances(data.get()) >= params.maxInstances) {
        return {};
    }
    if (impl.freeVoices.empty()) {
        Voice* const victim = impl.weakest();
        if (victim == nullptr || victim->priority >= params.priority) {
            if (!impl.warnedFull) {
                TESERRA_LOG_WARN(LogCategory::Audio,
                                 "Every voice of the audio engine is busy ({}): a sound is not played",
                                 impl.voiceCapacity);
                impl.warnedFull = true;
            }
            return {};
        }
        impl.release(*victim);
    }
    const u32 index = impl.freeVoices.back();
    Voice& voice = impl.voices[index];
    if (const Result<void> opened = impl.openSource(voice, clip, params.loop); !opened) {
        TESERRA_LOG_ERROR(LogCategory::Audio, "Could not start a voice: {}", opened.error().message);
        return {};
    }
    const ma_result result = ma_sound_init_from_data_source(&impl.engine, Impl::source(voice), 0,
                                                            impl.group(params.bus), &voice.sound);
    if (result != MA_SUCCESS) {
        impl.releaseSource(voice);
        TESERRA_LOG_ERROR(LogCategory::Audio, "Could not start a voice: {}", ma_result_description(result));
        return {};
    }
    impl.freeVoices.pop_back();
    voice.data = data;
    voice.handle = impl.handles.create(index);
    voice.priority = params.priority;
    voice.bus = params.bus;
    voice.order = ++impl.started;
    impl.lastStart.insert_or_assign(data.get(), now);
    ma_sound_set_volume(&voice.sound, std::max(impl.varied(params.volume, params.volumeVariation), 0.0F));
    ma_sound_set_pitch(&voice.sound, std::max(impl.varied(params.pitch, params.pitchVariation), 0.01F));
    ma_sound_set_pan(&voice.sound, std::clamp(params.pan, -1.0F, 1.0F));
    ma_sound_set_looping(&voice.sound, params.loop ? MA_TRUE : MA_FALSE);
    // Positional sound: linear distance attenuation, no Doppler (a moving 2D source would change pitch).
    ma_sound_set_attenuation_model(&voice.sound, ma_attenuation_model_linear);
    ma_sound_set_rolloff(&voice.sound, 1.0F);
    ma_sound_set_doppler_factor(&voice.sound, 0.0F);
    setDistances(voice.handle, params.minDistance, params.maxDistance);
    ma_sound_set_position(&voice.sound, params.position.x, params.position.y, params.position.z);
    ma_sound_set_spatialization_enabled(&voice.sound, params.spatial ? MA_TRUE : MA_FALSE);
    if (voice.disk != nullptr) {
        impl.addStream(*voice.disk);
    }
    ma_sound_start(&voice.sound);
    return voice.handle;
}

void AudioEngine::stop(VoiceHandle voice) {
    if (Voice* found = m_impl->find(voice)) {
        m_impl->release(*found);
    }
}

void AudioEngine::stopAll() {
    for (u32 index = 0; index < m_impl->voiceCapacity; ++index) {
        Voice& voice = m_impl->voices[index];
        if (!voice.handle.isNull()) {
            m_impl->release(voice);
        }
    }
}

bool AudioEngine::isPlaying(VoiceHandle voice) const {
    const Voice* found = m_impl->find(voice);
    return found != nullptr && ma_sound_at_end(&found->sound) == MA_FALSE;
}

f32 AudioEngine::volume(VoiceHandle voice) const {
    const Voice* found = m_impl->find(voice);
    return found != nullptr ? ma_sound_get_volume(&found->sound) : 0.0F;
}

f32 AudioEngine::pitch(VoiceHandle voice) const {
    const Voice* found = m_impl->find(voice);
    return found != nullptr ? ma_sound_get_pitch(&found->sound) : 0.0F;
}

void AudioEngine::setVolume(VoiceHandle voice, f32 volume) {
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_volume(&found->sound, std::max(volume, 0.0F));
    }
}

void AudioEngine::setPitch(VoiceHandle voice, f32 pitch) {
    TESERRA_ASSERT(pitch > 0.0F, "a voice's pitch is greater than 0, not {}", pitch);
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_pitch(&found->sound, pitch);
    }
}

void AudioEngine::setPan(VoiceHandle voice, f32 pan) {
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_pan(&found->sound, std::clamp(pan, -1.0F, 1.0F));
    }
}

void AudioEngine::setLooping(VoiceHandle voice, bool loop) {
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_looping(&found->sound, loop ? MA_TRUE : MA_FALSE);
    }
}

void AudioEngine::setSpatial(VoiceHandle voice, bool spatial) {
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_spatialization_enabled(&found->sound, spatial ? MA_TRUE : MA_FALSE);
    }
}

void AudioEngine::setPosition(VoiceHandle voice, Vec3 position) {
    if (Voice* found = m_impl->find(voice)) {
        ma_sound_set_position(&found->sound, position.x, position.y, position.z);
    }
}

void AudioEngine::setDistances(VoiceHandle voice, f32 minDistance, f32 maxDistance) {
    if (Voice* found = m_impl->find(voice)) {
        const f32 nearest = std::max(minDistance, 0.0F);
        ma_sound_set_min_distance(&found->sound, nearest);
        ma_sound_set_max_distance(&found->sound, std::max(maxDistance, nearest + 1e-3F));
    }
}

void AudioEngine::setListenerPosition(Vec3 position) {
    m_listener = position;
    ma_engine_listener_set_position(&m_impl->engine, 0, position.x, position.y, position.z);
}

void AudioEngine::setBusVolume(Bus bus, f32 volume) {
    m_impl->buses[static_cast<usize>(bus)].volume = std::max(volume, 0.0F);
    m_impl->applyBus(bus);
}

f32 AudioEngine::busVolume(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].volume;
}

void AudioEngine::setBusMuted(Bus bus, bool muted) {
    m_impl->buses[static_cast<usize>(bus)].muted = muted;
    m_impl->applyBus(bus);
}

bool AudioEngine::isBusMuted(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].muted;
}

void AudioEngine::setBusLowPass(Bus bus, f32 cutoffHz) {
    m_impl->setFilter(bus, true, cutoffHz);
}

f32 AudioEngine::busLowPass(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].lowPass;
}

void AudioEngine::setBusHighPass(Bus bus, f32 cutoffHz) {
    m_impl->setFilter(bus, false, cutoffHz);
}

f32 AudioEngine::busHighPass(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].highPass;
}

void AudioEngine::setBusEcho(Bus bus, f32 delaySeconds, f32 decay, f32 wet) {
    m_impl->setEcho(bus, delaySeconds, decay, wet);
}

f32 AudioEngine::busEchoDelay(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].echoDelay;
}

f32 AudioEngine::busEchoDecay(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].echoDecay;
}

f32 AudioEngine::busEchoWet(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].echoWet;
}

void AudioEngine::setBusReverb(Bus bus, f32 roomSize, f32 damping, f32 wet) {
    m_impl->setReverb(bus, roomSize, damping, wet);
}

f32 AudioEngine::busReverbRoomSize(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].reverbRoom;
}

f32 AudioEngine::busReverbDamping(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].reverbDamping;
}

f32 AudioEngine::busReverbWet(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].reverbWet;
}

void AudioEngine::setBusCompressor(Bus bus, const CompressorSettings& settings) {
    m_impl->setCompressor(bus, settings);
}

CompressorSettings AudioEngine::busCompressor(Bus bus) const noexcept {
    return m_impl->buses[static_cast<usize>(bus)].compressor;
}

std::string_view busName(Bus bus) noexcept {
    switch (bus) {
        case Bus::Master:
            return "Master";
        case Bus::Music:
            return "Music";
        case Bus::Effects:
            return "Effects";
    }
    return "Unknown";
}

u64 AudioEngine::streamUnderrunFrames() const noexcept {
    return m_impl->underrunFrames.load(std::memory_order_relaxed);
}

void AudioEngine::update() {
    TESERRA_ASSERT(std::this_thread::get_id() == m_owner,
                   "AudioEngine::update() only on the thread that created it");
    for (u32 index = 0; index < m_impl->voiceCapacity; ++index) {
        Voice& voice = m_impl->voices[index];
        if (!voice.handle.isNull() && ma_sound_at_end(&voice.sound) == MA_TRUE) {
            m_impl->release(voice);
        }
    }
}

void AudioEngine::render(std::span<f32> frames) {
    TESERRA_ASSERT(m_output == Output::Offline, "AudioEngine::render() needs the offline output");
    TESERRA_ASSERT(frames.size() % m_channels == 0, "{} samples are not whole frames of {} channels",
                   frames.size(), m_channels);
    Impl& impl = *m_impl;
    const ma_uint64 frameCount = frames.size() / m_channels;
    // Voices streamed from disk are read between steps of a quarter of their buffer, as often as the
    // streaming thread of a device reads them, so even a voice at pitch 2 never runs dry.
    const ma_uint64 step = std::max<ma_uint64>(1, (ma_uint64{m_sampleRate} * impl.streamBufferMilliseconds) /
                                                      (ma_uint64{kStreamFillsPerBuffer} * 1'000));
    ma_uint64 framesRead = 0;
    while (framesRead < frameCount) {
        impl.fillStreams();
        const ma_uint64 wanted =
            impl.streams.empty() ? frameCount - framesRead : std::min(step, frameCount - framesRead);
        ma_uint64 read = 0;
        ma_engine_read_pcm_frames(&impl.engine, frames.data() + (framesRead * m_channels), wanted, &read);
        framesRead += read;
        if (read < wanted) {
            break;
        }
    }
    std::fill(frames.begin() + static_cast<std::ptrdiff_t>(framesRead * m_channels), frames.end(), 0.0F);
}

} // namespace teserra::audio
