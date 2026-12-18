#include "decoder.hpp"

#include <algorithm>
#include <utility>

namespace teserra::audio::detail {

namespace {

// Frames decoded per read.
constexpr ma_uint64 kChunkFrames = 4'096;

} // namespace

Decoder::~Decoder() {
    if (m_ready) {
        ma_decoder_uninit(&m_decoder);
    }
}

Result<void> Decoder::open(std::span<const std::byte> file) {
    if (file.empty()) {
        return fail(ErrorCode::InvalidData, Module::Audio, "the file is empty");
    }
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    config.allocationCallbacks = allocationCallbacks();
    return opened(ma_decoder_init_memory(file.data(), file.size(), &config, &m_decoder));
}

Result<void> Decoder::open(std::shared_ptr<StreamedFile> file) {
    if (file == nullptr || file->reader == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "a clip streamed from disk needs an open file");
    }
    if (file->reader->size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Audio, "the file is empty");
    }
    m_file = std::move(file);
    m_fileSystem.callbacks = {.onOpen = onOpen,
                              .onOpenW = onOpenWide,
                              .onClose = onClose,
                              .onRead = onRead,
                              .onWrite = onWrite,
                              .onSeek = onSeek,
                              .onTell = onTell,
                              .onInfo = onInfo};
    m_fileSystem.owner = this;
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    config.allocationCallbacks = allocationCallbacks();
    // The path only reaches onOpen(), which opens the decoder's own file whatever it is.
    return opened(ma_decoder_init_vfs(&m_fileSystem, "stream", &config, &m_decoder));
}

Result<void> Decoder::opened(ma_result result) {
    if (result != MA_SUCCESS && m_readFailed) {
        return fail(ErrorCode::IoFailure, Module::Audio, "reading the file failed");
    }
    if (result != MA_SUCCESS) {
        return fail(ErrorCode::InvalidData, Module::Audio,
                    "not a WAV or OGG Vorbis file, or a malformed one ({})", ma_result_description(result));
    }
    m_ready = true;
    ma_format format = ma_format_unknown;
    ma_decoder_get_data_format(&m_decoder, &format, &m_channels, &m_sampleRate, nullptr, 0);
    if (m_channels == 0 || m_sampleRate == 0) {
        return fail(ErrorCode::InvalidData, Module::Audio, "the file has {} channels at {} Hz", m_channels,
                    m_sampleRate);
    }
    if (m_channels > AudioClip::kMaxChannels) {
        return fail(ErrorCode::Unsupported, Module::Audio,
                    "the file has {} channels; clips are mono or stereo", m_channels);
    }
    if (m_sampleRate < kMinSampleRate || m_sampleRate > kMaxSampleRate) {
        return fail(ErrorCode::Unsupported, Module::Audio,
                    "the file's sample rate is {} Hz, not {} Hz to {} Hz", m_sampleRate, kMinSampleRate,
                    kMaxSampleRate);
    }
    // 0 when the decoder cannot tell before decoding.
    if (ma_decoder_get_length_in_pcm_frames(&m_decoder, &m_length) != MA_SUCCESS) {
        m_length = 0;
    }
    return {};
}

Result<std::vector<f32>> Decoder::decode(const AudioDecodeConfig& config) {
    const auto tooLong = [&] {
        return fail(
            ErrorCode::Unsupported, Module::Audio,
            "the decoded clip would need more than {} bytes; stream it (\"stream\": true in its sidecar)",
            config.maxDecodedBytes);
    };
    const usize frameBytes = usize{m_channels} * sizeof(f32);
    const usize maxFrames = config.maxDecodedBytes / frameBytes;
    if (m_length > maxFrames) {
        return tooLong();
    }
    std::vector<f32> samples;
    samples.reserve(static_cast<usize>(m_length) * m_channels);
    std::vector<f32> chunk(static_cast<usize>(kChunkFrames) * m_channels);
    for (;;) {
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&m_decoder, chunk.data(), kChunkFrames, &read);
        samples.insert(samples.end(), chunk.begin(),
                       chunk.begin() + static_cast<std::ptrdiff_t>(read * m_channels));
        if (samples.size() / m_channels > maxFrames) {
            return tooLong();
        }
        if (result == MA_AT_END || read == 0) {
            break;
        }
        if (result != MA_SUCCESS) {
            return fail(ErrorCode::InvalidData, Module::Audio, "decoding failed after {} frames ({})",
                        samples.size() / m_channels, ma_result_description(result));
        }
    }
    const u64 frames = samples.size() / m_channels;
    if (m_length != 0 && frames < m_length) {
        return fail(ErrorCode::InvalidData, Module::Audio, "the file is truncated: {} of its {} frames",
                    frames, m_length);
    }
    return samples;
}

Decoder* Decoder::owner(ma_vfs* vfs) noexcept {
    return static_cast<FileSystem*>(vfs)->owner;
}

// The file system: one file, the decoder's, read at the decoder's position. miniaudio opens it once, while
// the decoder opens, and closes it when the decoder is uninitialized.

ma_result Decoder::onOpen(ma_vfs* vfs, const char* /*path*/, ma_uint32 mode, ma_vfs_file* file) {
    if ((mode & MA_OPEN_MODE_WRITE) != 0) {
        return MA_ACCESS_DENIED;
    }
    Decoder* const decoder = owner(vfs);
    decoder->m_position = 0;
    *file = decoder;
    return MA_SUCCESS;
}

ma_result Decoder::onOpenWide(ma_vfs* vfs, const wchar_t* /*path*/, ma_uint32 mode, ma_vfs_file* file) {
    return onOpen(vfs, nullptr, mode, file);
}

ma_result Decoder::onClose(ma_vfs* /*vfs*/, ma_vfs_file /*file*/) {
    return MA_SUCCESS;
}

ma_result Decoder::onRead(ma_vfs* vfs, ma_vfs_file /*file*/, void* destination, size_t size, size_t* read) {
    Decoder* const decoder = owner(vfs);
    StreamedFile& file = *decoder->m_file;
    const std::scoped_lock lock(file.mutex);
    const u64 left = file.reader->size() - std::min(decoder->m_position, file.reader->size());
    const usize count = static_cast<usize>(std::min<u64>(size, left));
    *read = 0;
    if (count == 0) {
        return size == 0 ? MA_SUCCESS : MA_AT_END;
    }
    if (!file.reader->read(decoder->m_position, {static_cast<std::byte*>(destination), count})) {
        decoder->m_readFailed = true;
        return MA_IO_ERROR;
    }
    decoder->m_position += count;
    *read = count;
    return MA_SUCCESS;
}

ma_result Decoder::onWrite(ma_vfs* /*vfs*/, ma_vfs_file /*file*/, const void* /*source*/, size_t /*size*/,
                           size_t* written) {
    *written = 0;
    return MA_ACCESS_DENIED;
}

ma_result Decoder::onSeek(ma_vfs* vfs, ma_vfs_file /*file*/, ma_int64 offset, ma_seek_origin origin) {
    Decoder* const decoder = owner(vfs);
    const auto size = static_cast<ma_int64>(decoder->m_file->reader->size());
    ma_int64 base = 0;
    if (origin == ma_seek_origin_current) {
        base = static_cast<ma_int64>(decoder->m_position);
    } else if (origin == ma_seek_origin_end) {
        base = size;
    }
    const ma_int64 position = base + offset;
    if (position < 0 || position > size) {
        return MA_BAD_SEEK;
    }
    decoder->m_position = static_cast<u64>(position);
    return MA_SUCCESS;
}

ma_result Decoder::onTell(ma_vfs* vfs, ma_vfs_file /*file*/, ma_int64* cursor) {
    *cursor = static_cast<ma_int64>(owner(vfs)->m_position);
    return MA_SUCCESS;
}

ma_result Decoder::onInfo(ma_vfs* vfs, ma_vfs_file /*file*/, ma_file_info* info) {
    info->sizeInBytes = owner(vfs)->m_file->reader->size();
    return MA_SUCCESS;
}

} // namespace teserra::audio::detail
