#include "disk_stream.hpp"

#include <teserra/core/log.hpp>

#include <algorithm>
#include <span>

namespace teserra::audio::detail {

namespace {

// The engine's data source functions. The stream manages its own loop: it never ends while it loops, so
// miniaudio does not seek it back.
constexpr u32 kSourceFlags = MA_DATA_SOURCE_SELF_MANAGED_RANGE_AND_LOOP_POINT;

// Frames a read without a destination skips at a time.
constexpr usize kSkipFrames = 256;

} // namespace

Result<std::unique_ptr<DiskStream>> DiskStream::open(const DiskStreamConfig& config) {
    TESERRA_ASSERT(config.bufferMilliseconds > 0 && config.underrunFrames != nullptr,
                   "a disk stream needs a buffer and an underrun counter");
    std::unique_ptr<DiskStream> stream(new DiskStream(config));
    Decoder& decoder = stream->m_decoder;
    TESERRA_TRY(decoder.open(config.file));
    stream->m_channels = decoder.channels();
    stream->m_sampleRate = decoder.sampleRate();
    stream->m_length.store(decoder.length(), std::memory_order_relaxed);
    ma_format format = ma_format_unknown;
    ma_uint32 channels = 0;
    ma_uint32 rate = 0;
    ma_decoder_get_data_format(&decoder.handle(), &format, &channels, &rate, stream->m_channelMap.data(),
                               stream->m_channelMap.size());
    const u64 capacity = std::max<u64>(1, (u64{stream->m_sampleRate} * config.bufferMilliseconds) / 1'000);
    stream->m_ring.emplace(stream->m_channels, static_cast<u32>(capacity));

    ma_data_source_config sourceConfig = ma_data_source_config_init();
    static constexpr ma_data_source_vtable kVtable{.onRead = onRead,
                                                   .onSeek = onSeek,
                                                   .onGetDataFormat = onGetDataFormat,
                                                   .onGetCursor = onGetCursor,
                                                   .onGetLength = onGetLength,
                                                   .onSetLooping = onSetLooping,
                                                   .flags = kSourceFlags};
    sourceConfig.vtable = &kVtable;
    if (const ma_result result = ma_data_source_init(&sourceConfig, &stream->m_source.base);
        result != MA_SUCCESS) {
        return fail(ErrorCode::Internal, Module::Audio, "could not create a stream's data source: {}",
                    ma_result_description(result));
    }
    stream->m_sourceReady = true;
    stream->fill();
    return stream;
}

DiskStream::DiskStream(const DiskStreamConfig& config)
    : m_underrunFrames(config.underrunFrames), m_loopStart(config.loopStart), m_looping(config.loop) {
    m_source.owner = this;
}

DiskStream::~DiskStream() {
    if (m_sourceReady) {
        ma_data_source_uninit(&m_source.base);
    }
}

void DiskStream::fill() noexcept {
    if (m_ended.load(std::memory_order_relaxed)) {
        // Looping was turned on after the end: start over, behind the frames the ring still holds.
        if (!m_looping.load(std::memory_order_relaxed) || !restart()) {
            return;
        }
        m_ended.store(false, std::memory_order_release);
    }
    if (!m_ring.has_value()) {
        return; // not opened
    }
    StreamRing& ring = *m_ring;
    bool restarted = false; // since the last frame decoded, so an empty loop cannot spin
    for (;;) {
        const std::span<f32> free = ring.writable();
        if (free.empty()) {
            return;
        }
        const ma_uint64 wanted = free.size() / m_channels;
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&m_decoder.handle(), free.data(), wanted, &read);
        if (read > 0) {
            ring.commit(static_cast<u32>(read));
            m_decodedPosition += read;
            restarted = false;
        }
        if (read == wanted && result == MA_SUCCESS) {
            continue;
        }
        if (m_decoder.readFailed() || (result != MA_SUCCESS && result != MA_AT_END)) {
            // A read error: the voice plays what it has, then ends.
            TESERRA_LOG_WARN(LogCategory::Audio,
                             "A clip streamed from disk stops early: reading its file failed");
            m_ended.store(true, std::memory_order_release);
            return;
        }
        if (read > 0) {
            continue; // the next read tells whether this was the end
        }
        if (m_length.load(std::memory_order_relaxed) == 0) {
            m_length.store(m_decodedPosition, std::memory_order_relaxed);
        }
        if (restarted || !m_looping.load(std::memory_order_relaxed) || !restart()) {
            m_ended.store(true, std::memory_order_release);
            return;
        }
        restarted = true;
    }
}

bool DiskStream::restart() noexcept {
    // A loop start past the end of a file whose length was not known loops the whole file.
    const u64 start = m_loopStart < m_length.load(std::memory_order_relaxed) ? m_loopStart : 0;
    if (ma_decoder_seek_to_pcm_frame(&m_decoder.handle(), start) != MA_SUCCESS) {
        return false;
    }
    m_decodedPosition = start;
    return true;
}

u64 DiskStream::cursor() const noexcept {
    const u64 played = m_played.load(std::memory_order_relaxed);
    const u64 length = m_length.load(std::memory_order_relaxed);
    if (length == 0 || played <= length) {
        return played;
    }
    const u64 start = m_loopStart < length ? m_loopStart : 0;
    return start + ((played - length) % (length - start));
}

// The data source, called on the audio thread (and on the main thread for the format, cursor and length).

ma_result DiskStream::onRead(ma_data_source* source, void* frames, ma_uint64 count, ma_uint64* read) {
    DiskStream& self = *static_cast<Source*>(source)->owner;
    *read = 0;
    if (frames == nullptr) {
        // A skip: read into a scratch buffer and drop the frames.
        std::array<f32, kSkipFrames * AudioClip::kMaxChannels> scratch{};
        while (*read < count) {
            ma_uint64 skipped = 0;
            const ma_uint64 step = std::min<ma_uint64>(count - *read, kSkipFrames);
            const ma_result result = onRead(source, scratch.data(), step, &skipped);
            *read += skipped;
            if (result != MA_SUCCESS) {
                return result;
            }
        }
        return MA_SUCCESS;
    }
    // Whether the decoder is done is read before the ring, so every frame it wrote before is in the ring.
    const bool ended = self.m_ended.load(std::memory_order_acquire);
    const u64 samples = count * self.m_channels;
    const std::span<f32> out{static_cast<f32*>(frames), static_cast<usize>(samples)};
    const u32 got = self.m_ring.has_value() ? self.m_ring->read(out) : 0U;
    self.m_played.fetch_add(got, std::memory_order_relaxed);
    if (got == count) {
        *read = count;
        return MA_SUCCESS;
    }
    if (ended) {
        *read = got;
        return MA_AT_END;
    }
    // The disk fell behind: silence for the rest, counted, and the voice goes on.
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(usize{got} * self.m_channels), out.end(), 0.0F);
    self.m_underrunFrames->fetch_add(count - got, std::memory_order_relaxed);
    *read = count;
    return MA_SUCCESS;
}

ma_result DiskStream::onSeek(ma_data_source* /*source*/, ma_uint64 /*frame*/) {
    // The engine never seeks a voice, and the stream loops by itself.
    return MA_NOT_IMPLEMENTED;
}

ma_result DiskStream::onGetDataFormat(ma_data_source* source, ma_format* format, ma_uint32* channels,
                                      ma_uint32* sampleRate, ma_channel* channelMap,
                                      size_t channelMapCapacity) {
    const DiskStream& self = *static_cast<Source*>(source)->owner;
    *format = ma_format_f32;
    *channels = self.m_channels;
    *sampleRate = self.m_sampleRate;
    if (channelMap != nullptr) {
        std::copy_n(self.m_channelMap.begin(), std::min<size_t>(channelMapCapacity, self.m_channels),
                    channelMap);
    }
    return MA_SUCCESS;
}

ma_result DiskStream::onGetCursor(ma_data_source* source, ma_uint64* cursor) {
    *cursor = static_cast<Source*>(source)->owner->cursor();
    return MA_SUCCESS;
}

ma_result DiskStream::onGetLength(ma_data_source* source, ma_uint64* length) {
    *length = static_cast<Source*>(source)->owner->m_length.load(std::memory_order_relaxed);
    return *length != 0 ? MA_SUCCESS : MA_NOT_IMPLEMENTED;
}

ma_result DiskStream::onSetLooping(ma_data_source* source, ma_bool32 looping) {
    static_cast<Source*>(source)->owner->m_looping.store(looping == MA_TRUE, std::memory_order_relaxed);
    return MA_SUCCESS;
}

} // namespace teserra::audio::detail
