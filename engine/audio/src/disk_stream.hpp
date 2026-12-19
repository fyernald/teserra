#pragma once
// A voice's source of a clip streamed from disk (ADR-0040): the engine's streaming thread reads and decodes
// the file into a ring a buffer ahead, and the audio thread mixes from the ring, so no disk read ever waits
// in the mix. The memory is the ring and the decoder, whatever the file's length.

#include <teserra/audio/audio_clip.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include "decoder.hpp"
#include "miniaudio_config.hpp"
#include "stream_ring.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <optional>

namespace teserra::audio::detail {

/// What a voice streams from disk with, and how far ahead.
struct DiskStreamConfig {
    /// The clip's file.
    std::shared_ptr<StreamedFile> file;
    /// Where a looping voice starts over, in frames of the file.
    u64 loopStart = 0;
    /// Whether the voice starts looping (the engine sets it again on the sound, which keeps it).
    bool loop = false;
    /// How much the ring holds, in milliseconds of the clip.
    u32 bufferMilliseconds = 0;
    /// Where silence played while the ring was empty is counted, in frames; outlives the stream.
    std::atomic<u64>* underrunFrames = nullptr;
};

/// A miniaudio data source of a file streamed from disk: fill() decodes on the streaming thread, and the
/// audio thread reads. miniaudio keeps pointers into it, so it never moves.
class DiskStream {
public:
    /// Opens the file and fills the ring, so the voice starts with sound. Errors as Decoder::open().
    [[nodiscard]] static Result<std::unique_ptr<DiskStream>> open(const DiskStreamConfig& config);

    DiskStream(const DiskStream&) = delete;
    DiskStream& operator=(const DiskStream&) = delete;
    DiskStream(DiskStream&&) = delete;
    DiskStream& operator=(DiskStream&&) = delete;
    ~DiskStream();

    /// The data source to play.
    [[nodiscard]] ma_data_source* source() noexcept { return &m_source.base; }

    /// Decodes until the ring is full or the file ends (and, looping, starts over at the loop start). Only
    /// on one thread at a time: the engine's streaming thread, or the one that renders an offline mix.
    void fill() noexcept;

private:
    // The data source: miniaudio's base first, as miniaudio requires, then the way back to the stream.
    struct Source {
        ma_data_source_base base;
        DiskStream* owner;
    };

    explicit DiskStream(const DiskStreamConfig& config);

    // Starts the decoder over at the loop start; false if it cannot.
    [[nodiscard]] bool restart() noexcept;
    // The frame of the file that the frames read so far end at, looping like the voice.
    [[nodiscard]] u64 cursor() const noexcept;

    static ma_result onRead(ma_data_source* source, void* frames, ma_uint64 count, ma_uint64* read);
    static ma_result onSeek(ma_data_source* source, ma_uint64 frame);
    static ma_result onGetDataFormat(ma_data_source* source, ma_format* format, ma_uint32* channels,
                                     ma_uint32* sampleRate, ma_channel* channelMap,
                                     size_t channelMapCapacity);
    static ma_result onGetCursor(ma_data_source* source, ma_uint64* cursor);
    static ma_result onGetLength(ma_data_source* source, ma_uint64* length);
    static ma_result onSetLooping(ma_data_source* source, ma_bool32 looping);

    Source m_source{};
    bool m_sourceReady = false;
    Decoder m_decoder;
    // Made once the decoder tells the file's channels and rate.
    std::optional<StreamRing> m_ring;
    u32 m_channels = 0;
    u32 m_sampleRate = 0;
    std::array<ma_channel, AudioClip::kMaxChannels> m_channelMap{};
    std::atomic<u64>* m_underrunFrames;

    // The streaming side: where the decoder is in the file, and the frames it decoded since the start.
    u64 m_loopStart;
    u64 m_decodedPosition = 0;
    // The file's length in frames: from its header, or found when the decoder reaches its end; 0 until known.
    std::atomic<u64> m_length{0};
    // Whether the decoder reached the end and will not start over: the ring holds the last frames.
    std::atomic<bool> m_ended{false};
    // Whether the voice loops, set by the engine on the main thread.
    std::atomic<bool> m_looping;
    // Frames the audio thread took from the ring.
    std::atomic<u64> m_played{0};
};

} // namespace teserra::audio::detail
