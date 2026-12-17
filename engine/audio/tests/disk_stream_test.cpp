// Clips streamed from disk (ADR-0040): a long track plays from a small buffer that the mix refills as it
// goes, with no allocation and no gap; loop points for every kind of clip; and the loader, which opens the
// file instead of reading it whole.
//
// Files are WAVs of 16-bit samples. A voice passes through the engine's resampler even at the clip's own
// rate and pitch 1, which delays it by a few frames, so a streamed voice is held to what the engine mixes for
// the same frames given whole (mixOf()), frame by frame.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/audio/audio_clip.hpp>
#include <teserra/audio/audio_engine.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "wav.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::audio;
using Catch::Approx;
using test::WavFormat;
using test::writeWav;

namespace {

// The bytes of a 16-bit mono WAV whose frame i is sampleAt(i), built in place so a long file costs no more
// than its own bytes.
std::vector<std::byte> monoWav(u32 sampleRate, u64 frames, const std::function<i16(u64)>& sampleAt) {
    std::vector<std::byte> bytes = writeWav(WavFormat::Pcm16, sampleRate, 1, {});
    // The header of writeWav(): the RIFF size at offset 4 and the data size at offset 40.
    const auto dataSize = static_cast<u32>(frames * sizeof(i16));
    const u32 riffSize = static_cast<u32>(bytes.size()) - 8 + dataSize;
    std::memcpy(bytes.data() + 4, &riffSize, sizeof(riffSize));
    std::memcpy(bytes.data() + 40, &dataSize, sizeof(dataSize));
    const usize header = bytes.size();
    bytes.resize(header + dataSize);
    for (u64 frame = 0; frame < frames; ++frame) {
        const i16 sample = sampleAt(frame);
        std::memcpy(bytes.data() + header + (frame * sizeof(i16)), &sample, sizeof(sample));
    }
    return bytes;
}

f32 valueOf(i16 sample) {
    return static_cast<f32>(sample) / 32768.0F;
}

// Reads a shared file and counts what is read, as a file on disk would be read.
class CountingReader final : public platform::FileReader {
public:
    struct Counts {
        u64 bytes = 0;
        u64 largestRead = 0;
    };

    CountingReader(std::shared_ptr<const std::vector<std::byte>> file, std::shared_ptr<Counts> counts,
                   u64 failFrom = ~u64{0})
        : m_file(std::move(file)), m_counts(std::move(counts)), m_failFrom(failFrom) {}

    [[nodiscard]] u64 size() const noexcept override { return m_file->size(); }

    [[nodiscard]] Result<void> read(u64 offset, std::span<std::byte> bytes) override {
        if (offset + bytes.size() > m_failFrom) {
            return fail(ErrorCode::IoFailure, Module::Platform, "the disk stopped answering");
        }
        if (offset > m_file->size() || bytes.size() > m_file->size() - offset) {
            return fail(ErrorCode::InvalidArgument, Module::Platform, "read past the end");
        }
        std::memcpy(bytes.data(), m_file->data() + offset, bytes.size());
        m_counts->bytes += bytes.size();
        m_counts->largestRead = std::max<u64>(m_counts->largestRead, bytes.size());
        return {};
    }

private:
    std::shared_ptr<const std::vector<std::byte>> m_file;
    std::shared_ptr<Counts> m_counts;
    u64 m_failFrom;
};

AudioClip fromDisk(std::vector<std::byte> bytes, const std::shared_ptr<CountingReader::Counts>& counts,
                   u64 failFrom = ~u64{0}) {
    auto file = std::make_shared<const std::vector<std::byte>>(std::move(bytes));
    Result<AudioClip> clip =
        AudioClip::streamFromFile(std::make_unique<CountingReader>(file, counts, failFrom));
    REQUIRE(clip.has_value());
    return *std::move(clip);
}

std::unique_ptr<AudioEngine> offlineEngine(u32 sampleRate) {
    auto engine = AudioEngine::create({.output = Output::Offline, .sampleRate = sampleRate});
    REQUIRE(engine.has_value());
    return std::move(*engine);
}

f32 left(std::span<const f32> mix, usize frame) {
    return mix[frame * 2];
}

// A saw of 512 frames that rises over the 16-bit range.
constexpr u64 kSawPeriod = 512;
i16 saw(u64 frame) {
    return static_cast<i16>((static_cast<i32>(frame % kSawPeriod) * 128) - 32'768);
}

// The stereo mix of `mixFrames` frames that an engine at `sampleRate` makes for a mono clip whose frame i is
// sampleAt(i), decoded whole: what a streamed voice of the same frames must mix.
std::vector<f32> mixOf(u32 sampleRate, usize clipFrames, usize mixFrames,
                       const std::function<i16(u64)>& sampleAt) {
    std::vector<f32> samples(clipFrames);
    for (usize frame = 0; frame < clipFrames; ++frame) {
        samples[frame] = valueOf(sampleAt(frame));
    }
    const auto engine = offlineEngine(sampleRate);
    REQUIRE_FALSE(engine->play(*AudioClip::create(sampleRate, 1, samples)).isNull());
    std::vector<f32> mix(mixFrames * 2);
    engine->render(mix);
    return mix;
}

// What the engine mixes at `frame` of an endless saw, from `reference`, a mix of mixOf(saw) at least three
// periods long: the saw repeats, so frame f mixes as the frame of the second period with f's phase.
f32 sawMixAt(std::span<const f32> reference, u64 frame) {
    return left(reference, static_cast<usize>(kSawPeriod + (frame % kSawPeriod)));
}

} // namespace

TEST_CASE("AudioClip::streamFromFile: ten minutes play from a small buffer, without a gap or an allocation",
          "[audio][stream]") {
    constexpr u32 kRate = 8'000;
    constexpr u64 kFrames = u64{kRate} * 60 * 10;
    constexpr usize kChunk = 1'000;
    auto counts = std::make_shared<CountingReader::Counts>();
    std::vector<std::byte> bytes = monoWav(kRate, kFrames, saw);
    const u64 fileSize = bytes.size();
    const AudioClip clip = fromDisk(std::move(bytes), counts);
    CHECK(clip.isStreamed());
    CHECK(clip.isStreamedFromFile());
    CHECK(clip.samples().empty());
    CHECK(clip.frameCount() == kFrames);

    const std::vector<f32> reference = mixOf(kRate, 3 * kSawPeriod, 3 * kSawPeriod, saw);
    const auto engine = offlineEngine(kRate);
    REQUIRE_FALSE(engine->play(clip).isNull());
    std::vector<f32> mix(kChunk * 2);
    engine->render(mix); // the voice's first chunk
    CHECK(left(mix, 300) == Approx(left(reference, 300)).margin(1e-6));

    const test::AllocationCounter allocations;
    bool exact = true;
    for (u64 start = kChunk; start < kFrames; start += kChunk) {
        engine->render(mix);
        // A sample a chunk, at a phase of the saw that moves from chunk to chunk.
        const u64 frame = start + ((start / kChunk) % 400) + 50;
        exact = exact && left(mix, frame - start) == Approx(sawMixAt(reference, frame)).margin(1e-6);
    }
    CHECK(allocations.count() == 0);
    CHECK(exact);
    CHECK(left(mix, kChunk - 10) == Approx(sawMixAt(reference, kFrames - 10)).margin(1e-6));
    CHECK(engine->streamUnderrunFrames() == 0);

    // The file was read once, a part at a time: the header again for the voice, and no read near its size.
    CHECK(counts->bytes >= fileSize);
    CHECK(counts->bytes < fileSize + (u64{64} * 1'024));
    CHECK(counts->largestRead <= u64{64} * 1'024);

    // It ends with the file.
    engine->render(mix);
    engine->update();
    CHECK(engine->voiceCount() == 0);
}

TEST_CASE("AudioClip::withLoopStart: a looping voice plays the intro once, then the rest over and over",
          "[audio][stream]") {
    constexpr u32 kRate = 48'000;
    constexpr u64 kFrames = 100;
    constexpr u64 kLoopStart = 60;
    // Every frame its own value, so the mix shows which frame plays.
    const auto ramp = [](u64 frame) { return static_cast<i16>(frame * 64); };
    const std::vector<std::byte> wav = monoWav(kRate, kFrames, ramp);

    AudioClip clip;
    SECTION("decoded") {
        clip = *decodeAudio(wav);
    }
    SECTION("streamed from memory") {
        clip = *AudioClip::stream(wav);
    }
    SECTION("streamed from disk") {
        clip = fromDisk(wav, std::make_shared<CountingReader::Counts>());
    }
    REQUIRE(clip.frameCount() == kFrames);
    const AudioClip looped = *clip.withLoopStart(kLoopStart);
    CHECK(looped.loopStart() == kLoopStart);
    CHECK(clip.loopStart() == 0);

    constexpr usize kMixFrames = 400;
    const auto engine = offlineEngine(kRate);
    REQUIRE_FALSE(engine->play(looped, {.loop = true}).isNull());
    std::vector<f32> mix(kMixFrames * 2);
    engine->render(mix);
    CHECK(engine->streamUnderrunFrames() == 0);

    // The same as a clip of frames 0 to 99, then 60 to 99 over and over, played once.
    const std::vector<f32> reference = mixOf(kRate, kMixFrames, kMixFrames, [&](u64 frame) {
        return ramp(frame < kFrames ? frame : kLoopStart + ((frame - kFrames) % (kFrames - kLoopStart)));
    });
    usize first = kMixFrames; // the first frame that differs
    for (usize frame = 0; frame < kMixFrames && first == kMixFrames; ++frame) {
        if (left(mix, frame) != Approx(left(reference, frame)).margin(1e-6)) {
            first = frame;
        }
    }
    CHECK(first == kMixFrames);
    // It is not silence: frame 30 plays, and frame 110 plays frame 70 of the clip.
    CHECK(left(mix, 110) > left(mix, 30));
}

TEST_CASE("AudioClip::withLoopStart: the loop start is a frame of the clip", "[audio][stream]") {
    const std::vector<f32> samples(100, 0.5F);
    const AudioClip clip = *AudioClip::create(48'000, 1, samples);
    CHECK(clip.withLoopStart(99).has_value());
    CHECK(clip.withLoopStart(100).error().code == ErrorCode::InvalidArgument);
    CHECK(AudioClip{}.withLoopStart(1).error().code == ErrorCode::InvalidArgument);
    CHECK(AudioClip{}.withLoopStart(0).has_value());
}

TEST_CASE("AudioClip::streamFromFile: errors", "[audio][stream]") {
    CHECK(AudioClip::streamFromFile(nullptr).error().code == ErrorCode::InvalidArgument);

    auto counts = std::make_shared<CountingReader::Counts>();
    auto garbage = std::make_shared<const std::vector<std::byte>>(64, std::byte{7});
    CHECK(AudioClip::streamFromFile(std::make_unique<CountingReader>(garbage, counts)).error().code ==
          ErrorCode::InvalidData);

    // A file that cannot be read is an I/O failure, not a bad file.
    auto wav = std::make_shared<const std::vector<std::byte>>(monoWav(8'000, 100, saw));
    CHECK(AudioClip::streamFromFile(std::make_unique<CountingReader>(wav, counts, 0)).error().code ==
          ErrorCode::IoFailure);
}

TEST_CASE("AudioClip::streamFromFile: a file that stops being readable ends the voice", "[audio][stream]") {
    constexpr u32 kRate = 8'000;
    // Readable for its header and about a second.
    const AudioClip clip = fromDisk(monoWav(kRate, u64{kRate} * 10, saw),
                                    std::make_shared<CountingReader::Counts>(), 44 + 16'000);
    const std::vector<f32> reference = mixOf(kRate, 3 * kSawPeriod, 3 * kSawPeriod, saw);
    const auto engine = offlineEngine(kRate);
    REQUIRE_FALSE(engine->play(clip).isNull());
    std::vector<f32> mix(u64{kRate} * 3 * 2);
    const test::LogCapture logs;
    engine->render(mix);
    CHECK(left(mix, 100) == Approx(left(reference, 100)).margin(1e-6));
    engine->update();
    CHECK(engine->voiceCount() == 0);
    const auto warnings = std::ranges::count_if(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.message.find("stops early") != std::string::npos;
    });
    CHECK(warnings == 1);
}

TEST_CASE("AudioEngine::create() refuses a stream buffer out of range", "[audio][stream]") {
    CHECK(AudioEngine::create({.output = Output::Offline, .streamBufferMilliseconds = 10}).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(AudioEngine::create({.output = Output::Offline, .streamBufferMilliseconds = 20'000}).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(AudioEngine::create({.output = Output::Offline, .streamBufferMilliseconds = 50}).has_value());
}

TEST_CASE("AudioClipLoader: a streamed clip is opened, not read whole, and loops from its sidecar's frame",
          "[audio][stream]") {
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registerAssetLoaders(registry);

    files.addFile("/game/assets/music.wav", monoWav(8'000, 8'000, saw));
    files.addTextFile("/game/assets/music.wav.asset.json", R"({"stream": true, "loopStart": 4000})");

    const assets::Asset<AudioClip> music = registry.load<AudioClip>("assets://music.wav");
    REQUIRE(music.isLoaded());
    CHECK(music.get().isStreamedFromFile());
    CHECK(music.get().loopStart() == 4'000);
    CHECK(std::ranges::find(files.reads(), "/game/assets/music.wav") == files.reads().end());

    // A loop start past the end fails the load, which falls back to silence.
    const test::LogCapture logs;
    files.addFile("/game/assets/short.wav", monoWav(8'000, 100, saw));
    files.addTextFile("/game/assets/short.wav.asset.json", R"({"loopStart": 200})");
    const assets::Asset<AudioClip> tooFar = registry.load<AudioClip>("assets://short.wav");
    CHECK(tooFar.isFallback());
}
