#include <teserra/audio/audio_clip.hpp>

#include "decoder.hpp"

#include <array>
#include <utility>

namespace teserra::audio {

namespace {

using detail::Decoder;
using detail::kMaxSampleRate;
using detail::kMinSampleRate;

constexpr std::array<std::string_view, 2> kExtensions{"wav", "ogg"};

} // namespace

Result<AudioClip> AudioClip::create(u32 sampleRate, u32 channels, std::span<const f32> samples) {
    if (channels == 0 || channels > kMaxChannels) {
        return fail(ErrorCode::InvalidArgument, Module::Audio, "an audio clip has 1 or 2 channels, not {}",
                    channels);
    }
    if (sampleRate < kMinSampleRate || sampleRate > kMaxSampleRate) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "an audio clip's sample rate is {} Hz to {} Hz, not {} Hz", kMinSampleRate,
                    kMaxSampleRate, sampleRate);
    }
    if (samples.size() % channels != 0) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "{} samples are not whole frames of {} channels", samples.size(), channels);
    }
    if (samples.empty()) {
        return AudioClip{};
    }
    return AudioClip{std::make_shared<const ClipData>(ClipData{.sampleRate = sampleRate,
                                                               .channels = channels,
                                                               .frameCount = samples.size() / channels,
                                                               .samples = {samples.begin(), samples.end()},
                                                               .encoded = {},
                                                               .file = {}})};
}

Result<AudioClip> AudioClip::stream(std::span<const std::byte> file) {
    Decoder decoder;
    TESERRA_TRY(decoder.open(file));
    return AudioClip{std::make_shared<const ClipData>(ClipData{.sampleRate = decoder.sampleRate(),
                                                               .channels = decoder.channels(),
                                                               .frameCount = decoder.length(),
                                                               .samples = {},
                                                               .encoded = {file.begin(), file.end()},
                                                               .file = {}})};
}

Result<AudioClip> AudioClip::streamFromFile(std::unique_ptr<platform::FileReader> file) {
    if (file == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "a clip streamed from disk needs an open file");
    }
    auto streamed = std::make_shared<StreamedFile>();
    streamed->reader = std::move(file);
    u32 sampleRate = 0;
    u32 channels = 0;
    u64 length = 0;
    {
        Decoder decoder;
        TESERRA_TRY(decoder.open(streamed));
        sampleRate = decoder.sampleRate();
        channels = decoder.channels();
        length = decoder.length();
    }
    return AudioClip{std::make_shared<const ClipData>(ClipData{.sampleRate = sampleRate,
                                                               .channels = channels,
                                                               .frameCount = length,
                                                               .samples = {},
                                                               .encoded = {},
                                                               .file = std::move(streamed)})};
}

Result<AudioClip> AudioClip::withLoopStart(u64 frame) const {
    if (frame != 0 && (isEmpty() || (frameCount() != 0 && frame >= frameCount()))) {
        return fail(ErrorCode::InvalidArgument, Module::Audio,
                    "a clip of {} frames cannot loop from frame {}: it is not before the end", frameCount(),
                    frame);
    }
    AudioClip clip = *this;
    clip.m_loopStart = frame;
    return clip;
}

f64 AudioClip::durationSeconds() const noexcept {
    return m_data ? static_cast<f64>(m_data->frameCount) / static_cast<f64>(m_data->sampleRate) : 0.0;
}

std::span<const f32> AudioClip::samples() const noexcept {
    return m_data ? std::span<const f32>{m_data->samples} : std::span<const f32>{};
}

Result<AudioClip> decodeAudio(std::span<const std::byte> file, const AudioDecodeConfig& config) {
    Decoder decoder;
    TESERRA_TRY(decoder.open(file));
    Result<std::vector<f32>> samples = decoder.decode(config);
    if (!samples) {
        return Unexpected(std::move(samples.error()));
    }
    return AudioClip::create(decoder.sampleRate(), decoder.channels(), *samples);
}

std::span<const std::string_view> AudioClipLoader::extensions() const {
    return kExtensions;
}

bool AudioClipLoader::readsWholeFile(const assets::AssetImportSettings& settings) const {
    return !settings.stream;
}

Result<assets::PreparedAsset> AudioClipLoader::prepare(const assets::AssetPrepareContext& context,
                                                       std::span<const std::byte> bytes) const {
    if (context.settings().stream) {
        return assets::PreparedAsset{};
    }
    TESERRA_TRY_ASSIGN(AudioClip clip, decodeAudio(bytes, m_config));
    return assets::PreparedAsset::make(std::move(clip));
}

Result<AudioClip> AudioClipLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    const assets::AssetImportSettings& settings = context.settings();
    Result<AudioClip> clip = [&]() -> Result<AudioClip> {
        if (const auto* const decoded = context.prepared<AudioClip>()) {
            return *decoded; // a clip shares its samples
        }
        if (!settings.stream) {
            return decodeAudio(bytes, m_config);
        }
        TESERRA_TRY_ASSIGN(std::unique_ptr<platform::FileReader> file, context.openRead(context.path()));
        return AudioClip::streamFromFile(std::move(file));
    }();
    if (!clip || settings.loopStart == 0) {
        return clip;
    }
    return clip->withLoopStart(settings.loopStart);
}

void registerAssetLoaders(assets::AssetRegistry& registry) {
    registry.registerLoader<AudioClip>(std::make_unique<AudioClipLoader>());
    registry.setFallback(AudioClip{});
}

} // namespace teserra::audio
