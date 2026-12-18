#pragma once
// A miniaudio decoder of a WAV or OGG Vorbis file, in memory or streamed from disk (ADR-0027, ADR-0040): the
// clip loaders check and decode files with it, and each voice of a clip streamed from disk reads its file
// through one.

#include <teserra/audio/audio_clip.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include "miniaudio_config.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace teserra::audio::detail {

/// The lowest and highest sample rates of clips and of the mix.
inline constexpr u32 kMinSampleRate = 8'000;
inline constexpr u32 kMaxSampleRate = 384'000;

/// Decodes a file into `f32` samples at its own channels and rate. miniaudio keeps pointers into it, so it
/// never moves.
class Decoder {
public:
    Decoder() = default;
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;
    Decoder(Decoder&&) = delete;
    Decoder& operator=(Decoder&&) = delete;
    ~Decoder();

    /// Opens `file`, which must outlive the decoder, and checks its format: mono or stereo, at a sample
    /// rate the engine plays. Errors as decodeAudio().
    [[nodiscard]] Result<void> open(std::span<const std::byte> file);

    /// Opens a file streamed from disk, reading it at the decoder's own position, so several decoders of
    /// one file read it apart. Errors as the other open(), and IoFailure when reading the file fails.
    [[nodiscard]] Result<void> open(std::shared_ptr<StreamedFile> file);

    /// Decodes every frame that is left. A file that ends before the length its header gives is InvalidData;
    /// more than config.maxDecodedBytes is Unsupported.
    [[nodiscard]] Result<std::vector<f32>> decode(const AudioDecodeConfig& config);

    /// miniaudio's decoder, open.
    [[nodiscard]] ma_decoder& handle() noexcept { return m_decoder; }
    /// Samples per frame: 1 or 2.
    [[nodiscard]] u32 channels() const noexcept { return m_channels; }
    /// Frames per second.
    [[nodiscard]] u32 sampleRate() const noexcept { return m_sampleRate; }
    /// Frames in the file; 0 when the decoder cannot tell before decoding (OGG Vorbis).
    [[nodiscard]] u64 length() const noexcept { return m_length; }
    /// Whether a read of a file streamed from disk failed: what miniaudio then reports as the end is not.
    [[nodiscard]] bool readFailed() const noexcept { return m_readFailed; }

private:
    // miniaudio's virtual file system over m_file. A file system object starts with its callbacks, which
    // miniaudio calls with a pointer to it; `owner` leads back to the decoder.
    struct FileSystem {
        ma_vfs_callbacks callbacks;
        Decoder* owner;
    };

    // The decoder whose file system miniaudio calls.
    [[nodiscard]] static Decoder* owner(ma_vfs* vfs) noexcept;
    // Checks the result of opening and the format of the file.
    [[nodiscard]] Result<void> opened(ma_result result);

    static ma_result onOpen(ma_vfs* vfs, const char* path, ma_uint32 mode, ma_vfs_file* file);
    static ma_result onOpenWide(ma_vfs* vfs, const wchar_t* path, ma_uint32 mode, ma_vfs_file* file);
    static ma_result onClose(ma_vfs* vfs, ma_vfs_file file);
    static ma_result onRead(ma_vfs* vfs, ma_vfs_file file, void* destination, size_t size, size_t* read);
    static ma_result onWrite(ma_vfs* vfs, ma_vfs_file file, const void* source, size_t size, size_t* written);
    static ma_result onSeek(ma_vfs* vfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin);
    static ma_result onTell(ma_vfs* vfs, ma_vfs_file file, ma_int64* cursor);
    static ma_result onInfo(ma_vfs* vfs, ma_vfs_file file, ma_file_info* info);

    ma_decoder m_decoder{};
    bool m_ready = false;
    u32 m_channels = 0;
    u32 m_sampleRate = 0;
    ma_uint64 m_length = 0;
    // A file streamed from disk, and the decoder's position in it.
    FileSystem m_fileSystem{};
    std::shared_ptr<StreamedFile> m_file;
    u64 m_position = 0;
    // Whether a read of the file failed, which tells a broken disk from a broken file.
    bool m_readFailed = false;
};

} // namespace teserra::audio::detail
