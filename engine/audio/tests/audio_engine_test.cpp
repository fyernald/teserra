// AudioEngine with the offline output: voices are mixed on demand with render(), so the tests check the mixed
// samples themselves. Clips hold constant values, which every resampler keeps, so the checks are exact up to
// float rounding away from a clip's ends.

#include <teserra/audio/audio_engine.hpp>

#include <teserra/test/assert.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <vector>

using namespace teserra;
using namespace teserra::audio;
using Catch::Approx;

namespace {

constexpr u32 kRate = 48'000;

std::unique_ptr<AudioEngine> offlineEngine(u32 maxVoices = 32) {
    auto engine = AudioEngine::create({.output = Output::Offline, .maxVoices = maxVoices});
    REQUIRE(engine.has_value());
    return std::move(*engine);
}

// A mono clip of `frames` frames, every sample `value`.
AudioClip constantClip(f32 value, usize frames, u32 sampleRate = kRate) {
    const std::vector<f32> samples(frames, value);
    return *AudioClip::create(sampleRate, 1, samples);
}

// Mixes `frames` stereo frames.
std::vector<f32> render(AudioEngine& engine, usize frames) {
    std::vector<f32> mix(frames * 2);
    engine.render(mix);
    return mix;
}

f32 left(const std::vector<f32>& mix, usize frame) {
    return mix[frame * 2];
}

f32 right(const std::vector<f32>& mix, usize frame) {
    return mix[(frame * 2) + 1];
}

bool isSilent(const std::vector<f32>& mix) {
    return std::ranges::all_of(mix, [](f32 sample) { return sample == 0.0F; });
}

} // namespace

TEST_CASE("AudioEngine: the offline output mixes silence without voices", "[audio][engine]") {
    const auto engine = offlineEngine();
    CHECK(engine->output() == Output::Offline);
    CHECK(engine->sampleRate() == kRate);
    CHECK(engine->channels() == 2);
    CHECK(engine->maxVoices() == 32);
    CHECK(engine->voiceCount() == 0);
    CHECK(isSilent(render(*engine, 256)));
}

TEST_CASE("AudioEngine: a voice plays its clip at its volume", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.8F, 4800);
    const VoiceHandle voice = engine->play(clip, {.volume = 0.5F});
    REQUIRE_FALSE(voice.isNull());
    CHECK(engine->isPlaying(voice));
    CHECK(engine->voiceCount() == 1);

    const std::vector<f32> mix = render(*engine, 1024);
    // A mono clip goes to both channels.
    CHECK(left(mix, 512) == Approx(0.4F));
    CHECK(right(mix, 512) == Approx(0.4F));
}

TEST_CASE("AudioEngine: voices add up", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.25F, 4800);
    engine->play(clip);
    engine->play(clip, {.volume = 0.5F});
    const std::vector<f32> mix = render(*engine, 1024);
    CHECK(left(mix, 512) == Approx(0.375F));
}

TEST_CASE("AudioEngine: pan moves a voice between the channels", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 4800);
    engine->play(clip, {.pan = 1.0F});
    std::vector<f32> mix = render(*engine, 1024);
    CHECK(left(mix, 512) == Approx(0.0F).margin(1e-6));
    CHECK(right(mix, 512) > 0.4F);

    engine->stopAll();
    engine->play(clip, {.pan = -1.0F});
    mix = render(*engine, 1024);
    CHECK(left(mix, 512) > 0.4F);
    CHECK(right(mix, 512) == Approx(0.0F).margin(1e-6));
}

TEST_CASE("AudioEngine: a voice ends with its clip, and update() reclaims it", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 1000);
    const VoiceHandle voice = engine->play(clip);
    const std::vector<f32> mix = render(*engine, 2000);
    CHECK(left(mix, 500) == Approx(0.5F));
    CHECK(left(mix, 1500) == 0.0F);
    CHECK_FALSE(engine->isPlaying(voice));
    // Ended, but not reclaimed yet.
    CHECK(engine->voiceCount() == 1);

    engine->update();
    CHECK(engine->voiceCount() == 0);
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: a looping voice wraps around its clip", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 100);
    const VoiceHandle voice = engine->play(clip, {.loop = true});
    const std::vector<f32> mix = render(*engine, 1000);
    for (usize frame = 50; frame < 1000; frame += 37) {
        CHECK(left(mix, frame) == Approx(0.5F));
    }
    engine->update();
    CHECK(engine->isPlaying(voice));

    // Looping off: it ends at the end of the clip.
    engine->setLooping(voice, false);
    render(*engine, 200);
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: a stopped voice is silent at once and its handle is stale", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 48'000);
    const VoiceHandle voice = engine->play(clip, {.loop = true});
    render(*engine, 256);
    engine->stop(voice);
    CHECK_FALSE(engine->isPlaying(voice));
    CHECK(engine->voiceCount() == 0);
    CHECK(isSilent(render(*engine, 256)));

    // Stale and null handles are ignored.
    engine->stop(voice);
    engine->setVolume(voice, 1.0F);
    engine->setPitch(voice, 2.0F);
    engine->setPan(voice, 1.0F);
    engine->setLooping(voice, true);
    engine->stop(VoiceHandle{});
    CHECK_FALSE(engine->isPlaying(VoiceHandle{}));

    // The slot's next voice has a new handle; the old one stays stale.
    const VoiceHandle next = engine->play(clip);
    CHECK(next != voice);
    CHECK(engine->isPlaying(next));
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: setVolume() changes a playing voice", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.8F, 48'000);
    const VoiceHandle voice = engine->play(clip);
    CHECK(left(render(*engine, 512), 256) == Approx(0.8F));
    engine->setVolume(voice, 0.25F);
    CHECK(left(render(*engine, 512), 256) == Approx(0.2F));
}

TEST_CASE("AudioEngine: pitch 2 plays a clip in half the frames", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 4800);
    const VoiceHandle voice = engine->play(clip, {.pitch = 2.0F});
    render(*engine, 2300);
    CHECK(engine->isPlaying(voice));
    render(*engine, 200);
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: clips at other sample rates are resampled", "[audio][engine]") {
    const auto engine = offlineEngine();
    // 1200 frames at 24 kHz last 2400 frames at 48 kHz.
    const AudioClip clip = constantClip(0.5F, 1200, 24'000);
    const VoiceHandle voice = engine->play(clip);
    const std::vector<f32> mix = render(*engine, 2300);
    CHECK(left(mix, 1800) == Approx(0.5F));
    CHECK(engine->isPlaying(voice));
    render(*engine, 200);
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: a clip released while it plays finishes", "[audio][engine]") {
    const auto engine = offlineEngine();
    VoiceHandle voice;
    {
        const AudioClip clip = constantClip(0.5F, 1000);
        voice = engine->play(clip);
    } // the voice holds the last reference to the samples
    std::vector<f32> mix = render(*engine, 600);
    CHECK(left(mix, 300) == Approx(0.5F));
    mix = render(*engine, 600);
    CHECK(left(mix, 300) == Approx(0.5F)); // frame 900
    CHECK(left(mix, 500) == 0.0F);         // frame 1100
    engine->update();
    CHECK(engine->voiceCount() == 0);
    CHECK_FALSE(engine->isPlaying(voice));
}

TEST_CASE("AudioEngine: with every voice busy, play() returns a null handle and warns once",
          "[audio][engine]") {
    const auto engine = offlineEngine(2);
    const AudioClip clip = constantClip(0.1F, 48'000);
    const VoiceHandle first = engine->play(clip);
    const VoiceHandle second = engine->play(clip);
    REQUIRE_FALSE(first.isNull());
    REQUIRE_FALSE(second.isNull());

    const test::LogCapture capture;
    CHECK(engine->play(clip).isNull());
    CHECK(engine->play(clip).isNull());
    const auto warnings = std::ranges::count_if(
        capture.records(), [](const test::CapturedLog& record) { return record.level == LogLevel::Warn; });
    CHECK(warnings == 1);

    // A free voice plays again.
    engine->stop(first);
    CHECK_FALSE(engine->play(clip).isNull());
}

TEST_CASE("AudioEngine: an empty clip plays nothing", "[audio][engine]") {
    const auto engine = offlineEngine();
    CHECK(engine->play(AudioClip{}).isNull());
    CHECK(engine->voiceCount() == 0);
}

TEST_CASE("AudioEngine::create() refuses bad configs", "[audio][engine]") {
    CHECK(AudioEngine::create({.output = Output::Offline, .channels = 0}).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(AudioEngine::create({.output = Output::Offline, .channels = 6}).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(AudioEngine::create({.output = Output::Offline, .sampleRate = 1'000}).error().code ==
          ErrorCode::InvalidArgument);
    CHECK(AudioEngine::create({.output = Output::Offline, .maxVoices = 0}).error().code ==
          ErrorCode::InvalidArgument);
}

TEST_CASE("AudioEngine: a mono mix", "[audio][engine]") {
    auto engine = *AudioEngine::create({.output = Output::Offline, .channels = 1});
    engine->play(constantClip(0.5F, 4800), {.volume = 0.5F});
    std::vector<f32> mix(512);
    engine->render(mix);
    CHECK(mix[256] == Approx(0.25F));
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("AudioEngine: misuse asserts", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 100);
    REQUIRE_ASSERTS(engine->play(clip, {.pitch = 0.0F}));
    std::vector<f32> odd(3);
    REQUIRE_ASSERTS(engine->render(odd));
}
#endif

TEST_CASE("AudioEngine: bus volumes multiply with Master's", "[audio][engine][bus]") {
    const auto engine = offlineEngine();
    CHECK(engine->busVolume(Bus::Music) == 1.0F);
    engine->play(constantClip(0.8F, 48'000), {.bus = Bus::Music});
    engine->setBusVolume(Bus::Music, 0.5F);
    engine->setBusVolume(Bus::Master, 0.5F);
    CHECK(engine->busVolume(Bus::Music) == 0.5F);
    CHECK(left(render(*engine, 512), 256) == Approx(0.2F));
}

TEST_CASE("AudioEngine: a muted bus silences its voices only", "[audio][engine][bus]") {
    const auto engine = offlineEngine();
    engine->play(constantClip(0.25F, 48'000), {.bus = Bus::Music});
    const VoiceHandle effect = engine->play(constantClip(0.5F, 48'000)); // Effects by default
    engine->setBusMuted(Bus::Effects, true);
    CHECK(engine->isBusMuted(Bus::Effects));
    CHECK(left(render(*engine, 512), 256) == Approx(0.25F));
    // Muted voices keep playing, and come back with the bus's volume.
    CHECK(engine->isPlaying(effect));
    engine->setBusVolume(Bus::Effects, 0.5F);
    engine->setBusMuted(Bus::Effects, false);
    CHECK(left(render(*engine, 512), 256) == Approx(0.5F));

    engine->setBusMuted(Bus::Master, true);
    CHECK(isSilent(render(*engine, 512)));
}

TEST_CASE("AudioEngine: voices on Master skip the other buses", "[audio][engine][bus]") {
    const auto engine = offlineEngine();
    engine->play(constantClip(0.5F, 48'000), {.bus = Bus::Master});
    engine->setBusMuted(Bus::Music, true);
    engine->setBusMuted(Bus::Effects, true);
    CHECK(left(render(*engine, 512), 256) == Approx(0.5F));
    CHECK(busName(Bus::Effects) == "Effects");
}

TEST_CASE("AudioEngine: spatial voices are panned and attenuated around the listener",
          "[audio][engine][spatial]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F, 96'000);
    // Gains are smoothed over a few milliseconds: the checks look at the end of a long render.
    const auto settle = [&] { return render(*engine, 4'800); };

    SECTION("a voice right of the listener is louder on the right") {
        engine->play(
            clip,
            {.spatial = true, .position = {5.0F, 0.0F, 0.0F}, .minDistance = 1.0F, .maxDistance = 20.0F});
        const std::vector<f32> mix = settle();
        CHECK(right(mix, 4'799) > left(mix, 4'799) + 0.05F);
    }
    SECTION("beyond maxDistance it is silent") {
        engine->play(clip, {.spatial = true, .position = {-30.0F, 0.0F, 0.0F}, .maxDistance = 20.0F});
        const std::vector<f32> mix = settle();
        CHECK(left(mix, 4'799) == Approx(0.0F).margin(1e-4));
        CHECK(right(mix, 4'799) == Approx(0.0F).margin(1e-4));
    }
    SECTION("at the listener it plays at full volume, centered") {
        engine->setListenerPosition({3.0F, 2.0F, 0.0F});
        CHECK(engine->listenerPosition() == Vec3{3.0F, 2.0F, 0.0F});
        engine->play(clip, {.spatial = true, .position = {3.0F, 2.0F, 0.0F}});
        const std::vector<f32> mix = settle();
        CHECK(left(mix, 4'799) == Approx(0.5F).margin(1e-3));
        CHECK(right(mix, 4'799) == Approx(0.5F).margin(1e-3));
    }
    SECTION("moving the voice and the listener changes the side") {
        const VoiceHandle voice = engine->play(clip, {.spatial = true, .position = {4.0F, 0.0F, 0.0F}});
        settle();
        engine->setListenerPosition({8.0F, 0.0F, 0.0F}); // now the voice is on the left
        std::vector<f32> mix = settle();
        CHECK(left(mix, 4'799) > right(mix, 4'799) + 0.05F);
        engine->setSpatial(voice, false); // back to plain playback
        mix = settle();
        CHECK(left(mix, 4'799) == Approx(0.5F).margin(1e-3));
        CHECK(right(mix, 4'799) == Approx(0.5F).margin(1e-3));
    }
}

TEST_CASE("AudioEngine: a full mixer gives way to a more important sound, the oldest first",
          "[audio][engine]") {
    const auto engine = offlineEngine(2);
    const AudioClip clip = constantClip(0.1F, 48'000);
    const VoiceHandle first = engine->play(clip, {.priority = 100});
    const VoiceHandle second = engine->play(clip, {.priority = 100});
    {
        const test::LogCapture log;
        // As important as what plays: as before, it is not played.
        CHECK(engine->play(clip, {.priority = 100}).isNull());
        CHECK(engine->play(clip, {.priority = 20}).isNull());
    }
    const VoiceHandle third = engine->play(clip, {.priority = 200});
    REQUIRE_FALSE(third.isNull());
    CHECK_FALSE(engine->isPlaying(first));
    CHECK(engine->isPlaying(second));
    CHECK(engine->voiceCount() == 2);
    // Now the least important one gives way, though it is not the oldest of all.
    const VoiceHandle fourth = engine->play(clip, {.priority = 150});
    REQUIRE_FALSE(fourth.isNull());
    CHECK_FALSE(engine->isPlaying(second));
    CHECK(engine->isPlaying(third));
}

TEST_CASE("AudioEngine: a clip can limit its voices", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip hit = constantClip(0.1F, 480);
    const AudioClip other = constantClip(0.2F, 48'000);
    CHECK_FALSE(engine->play(hit, {.maxInstances = 2}).isNull());
    CHECK_FALSE(engine->play(hit, {.maxInstances = 2}).isNull());
    CHECK(engine->play(hit, {.maxInstances = 2}).isNull());
    CHECK_FALSE(engine->play(other, {.maxInstances = 2}).isNull()); // another clip counts apart
    static_cast<void>(render(*engine, 2048));                       // the short ones end
    CHECK_FALSE(engine->play(hit, {.maxInstances = 2}).isNull());
}

TEST_CASE("AudioEngine: a clip can ask for time between its starts", "[audio][engine]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.1F, 48'000);
    const PlayParams spaced{.minInterval = 0.1F};
    CHECK_FALSE(engine->play(clip, spaced).isNull());
    CHECK(engine->play(clip, spaced).isNull());
    static_cast<void>(render(*engine, kRate / 20)); // 50 ms
    CHECK(engine->play(clip, spaced).isNull());
    static_cast<void>(render(*engine, kRate / 16)); // past 100 ms
    CHECK_FALSE(engine->play(clip, spaced).isNull());
    CHECK_FALSE(engine->play(clip).isNull()); // without a minimum it starts at once
}

TEST_CASE("AudioEngine: pitch and volume vary within their share, the same for the same seed",
          "[audio][engine]") {
    const auto run = [] {
        auto engine = AudioEngine::create({.output = Output::Offline, .maxVoices = 64, .seed = 11});
        REQUIRE(engine.has_value());
        const AudioClip clip = constantClip(0.1F, 48'000);
        std::vector<f32> values;
        for (int i = 0; i < 40; ++i) {
            const VoiceHandle voice =
                (*engine)->play(clip, {.volume = 0.5F, .pitchVariation = 0.2F, .volumeVariation = 0.1F});
            values.push_back((*engine)->pitch(voice));
            values.push_back((*engine)->volume(voice));
        }
        const VoiceHandle plain = (*engine)->play(clip, {.volume = 0.5F, .pitch = 1.5F});
        CHECK((*engine)->pitch(plain) == 1.5F);
        CHECK((*engine)->volume(plain) == 0.5F);
        CHECK((*engine)->pitch(VoiceHandle{}) == 0.0F);
        return values;
    };
    const std::vector<f32> a = run();
    CHECK(a == run());
    for (usize i = 0; i < a.size(); i += 2) {
        CHECK(a[i] >= 0.8F);
        CHECK(a[i] <= 1.2F);
        CHECK(a[i + 1] >= 0.45F);
        CHECK(a[i + 1] <= 0.55F);
    }
    CHECK(a[0] != a[2]);
}

namespace {

// A mono sine of `frequency` Hz and amplitude 1, `frames` long.
AudioClip sineClip(f32 frequency, usize frames) {
    std::vector<f32> samples(frames);
    for (usize index = 0; index < frames; ++index) {
        samples[index] = std::sin(2.0F * std::numbers::pi_v<f32> * frequency * static_cast<f32>(index) /
                                  static_cast<f32>(kRate));
    }
    return *AudioClip::create(kRate, 1, samples);
}

// The root mean square of the left channel over the second half of `mix`, after the filters settled.
f32 rms(const std::vector<f32>& mix) {
    const usize frames = mix.size() / 2;
    const usize first = frames / 2;
    f64 sum = 0.0;
    for (usize frame = first; frame < frames; ++frame) {
        sum += static_cast<f64>(left(mix, frame)) * static_cast<f64>(left(mix, frame));
    }
    return static_cast<f32>(std::sqrt(sum / static_cast<f64>(frames - first)));
}

// The level of a tone played on `bus` while `setup` has run.
template <typename Setup>
f32 levelOf(f32 frequency, Bus bus, Setup&& setup) {
    const auto engine = offlineEngine();
    setup(*engine);
    const AudioClip clip = sineClip(frequency, 24'000);
    REQUIRE_FALSE(engine->play(clip, {.bus = bus}).isNull());
    return rms(render(*engine, 8192));
}

} // namespace

TEST_CASE("AudioEngine: a low-pass filter on a bus removes a tone above its cutoff",
          "[audio][engine][filter]") {
    constexpr f32 kUnfiltered = 0.7071F; // the RMS of a sine of amplitude 1
    CHECK(levelOf(10'000.0F, Bus::Effects, [](AudioEngine&) {}) == Approx(kUnfiltered).margin(0.02));
    CHECK(levelOf(10'000.0F, Bus::Effects, [](AudioEngine& e) { e.setBusLowPass(Bus::Effects, 500.0F); }) <
          0.01F);
    // A tone far below the cutoff passes.
    CHECK(levelOf(100.0F, Bus::Effects, [](AudioEngine& e) { e.setBusLowPass(Bus::Effects, 5000.0F); }) ==
          Approx(kUnfiltered).margin(0.03));
    // The filter belongs to its bus: Music is not touched.
    CHECK(levelOf(10'000.0F, Bus::Music, [](AudioEngine& e) { e.setBusLowPass(Bus::Effects, 500.0F); }) ==
          Approx(kUnfiltered).margin(0.02));
}

TEST_CASE("AudioEngine: a high-pass filter on a bus removes a tone below its cutoff",
          "[audio][engine][filter]") {
    constexpr f32 kUnfiltered = 0.7071F;
    CHECK(levelOf(100.0F, Bus::Music, [](AudioEngine& e) { e.setBusHighPass(Bus::Music, 4000.0F); }) < 0.01F);
    CHECK(levelOf(10'000.0F, Bus::Music, [](AudioEngine& e) { e.setBusHighPass(Bus::Music, 1000.0F); }) ==
          Approx(kUnfiltered).margin(0.03));
}

TEST_CASE("AudioEngine: a filter set to 0 is out of the path, and Music and Effects filter apart",
          "[audio][engine][filter]") {
    constexpr f32 kUnfiltered = 0.7071F;
    for (const Bus bus : {Bus::Music, Bus::Effects}) {
        CHECK(levelOf(10'000.0F, bus, [](AudioEngine& e) {
                  e.setBusLowPass(Bus::Music, 500.0F);
                  e.setBusLowPass(Bus::Effects, 500.0F);
              }) < 0.01F);
    }
    CHECK(levelOf(10'000.0F, Bus::Master, [](AudioEngine& e) { e.setBusLowPass(Bus::Music, 500.0F); }) ==
          Approx(kUnfiltered).margin(0.02)); // a voice on Master passes both
    // Turned on and off again, the mix is what it was without a filter.
    const auto engine = offlineEngine();
    const AudioClip constant = constantClip(0.5F, 48'000);
    engine->setBusLowPass(Bus::Effects, 300.0F);
    engine->setBusHighPass(Bus::Effects, 100.0F);
    engine->setBusLowPass(Bus::Effects, 0.0F);
    engine->setBusHighPass(Bus::Effects, 0.0F);
    engine->play(constant);
    const std::vector<f32> mix = render(*engine, 2048);
    CHECK(left(mix, 1024) == Approx(0.5F)); // exact: no filter touches it
    CHECK(levelOf(10'000.0F, Bus::Effects, [](AudioEngine& e) {
              e.setBusLowPass(Bus::Effects, 500.0F);
              e.setBusLowPass(Bus::Effects, 0.0F);
          }) == Approx(kUnfiltered).margin(0.02));
}

TEST_CASE("AudioEngine: the cutoff of a filter is kept in range and can change while a voice plays",
          "[audio][engine][filter]") {
    const auto engine = offlineEngine();
    CHECK(engine->busLowPass(Bus::Music) == 0.0F);
    CHECK(engine->busHighPass(Bus::Music) == 0.0F);
    engine->setBusLowPass(Bus::Music, 1.0F);
    CHECK(engine->busLowPass(Bus::Music) == 20.0F);
    engine->setBusLowPass(Bus::Music, 1.0e9F);
    CHECK(engine->busLowPass(Bus::Music) == Approx(static_cast<f32>(kRate) * 0.45F));
    engine->setBusHighPass(Bus::Music, -5.0F);
    CHECK(engine->busHighPass(Bus::Music) == 0.0F);

    const AudioClip clip = sineClip(10'000.0F, 48'000);
    engine->play(clip, {.bus = Bus::Music});
    engine->setBusLowPass(Bus::Music, 20'000.0F);
    const f32 open = rms(render(*engine, 4096));
    engine->setBusLowPass(Bus::Music, 300.0F); // closed while it plays
    render(*engine, 2048);
    const f32 closed = rms(render(*engine, 4096));
    CHECK(open > 0.5F);
    CHECK(closed < 0.02F);
}

namespace {

// A mono clip of one sample of 1 followed by `frames - 1` of silence.
AudioClip impulseClip(usize frames) {
    std::vector<f32> samples(frames, 0.0F);
    samples[0] = 1.0F;
    return *AudioClip::create(kRate, 1, samples);
}

// The left channel of the first `frames` frames of an impulse played on `bus` after `setup` has run.
template <typename Setup>
std::vector<f32> echoOf(Bus bus, usize frames, Setup&& setup) {
    const auto engine = offlineEngine();
    setup(*engine);
    const AudioClip clip = impulseClip(16);
    REQUIRE_FALSE(engine->play(clip, {.bus = bus}).isNull());
    return render(*engine, frames);
}

} // namespace

// The frame of the loudest left sample.
usize peakFrame(const std::vector<f32>& mix) {
    usize peak = 0;
    for (usize frame = 0; frame < mix.size() / 2; ++frame) {
        if (std::abs(left(mix, frame)) > std::abs(left(mix, peak))) {
            peak = frame;
        }
    }
    return peak;
}

TEST_CASE("AudioEngine: an echo on a bus repeats its sound, each time quieter, after the clip ended",
          "[audio][engine][echo]") {
    constexpr usize kDelay = 4800; // 0.1 s
    const std::vector<f32> dry = echoOf(Bus::Effects, 16'000, [](AudioEngine&) {});
    const std::vector<f32> mix =
        echoOf(Bus::Effects, 16'000, [](AudioEngine& e) { e.setBusEcho(Bus::Effects, 0.1F, 0.5F, 1.0F); });

    // Where the impulse sounds, and how loud.
    const usize at = peakFrame(dry);
    const f32 level = left(dry, at);
    REQUIRE(level > 0.1F);
    // The dry sound is as it was, and nothing else comes before the delay.
    CHECK(left(mix, at) == Approx(level));
    CHECK(left(mix, at + kDelay / 2) == 0.0F);
    // The first repeat comes at the delay, long after the 16 frames of the clip, and the next ones at the
    // decay of the one before.
    const f32 first = left(mix, at + kDelay);
    const f32 second = left(mix, at + (2 * kDelay));
    CHECK(first > 0.3F * level);
    CHECK(second == Approx(0.5F * first).margin(0.02F * first));
    CHECK(left(mix, at + (3 * kDelay)) == Approx(0.25F * first).margin(0.02F * first));
    // Without an echo the same frames are silent.
    CHECK(left(dry, at + kDelay) == 0.0F);
}

TEST_CASE("AudioEngine: the wet share sets how loud the echo is, and the echo belongs to its bus",
          "[audio][engine][echo]") {
    constexpr usize kDelay = 2400; // 0.05 s
    const std::vector<f32> loud =
        echoOf(Bus::Music, 4000, [](AudioEngine& e) { e.setBusEcho(Bus::Music, 0.05F, 0.5F, 1.0F); });
    const std::vector<f32> quiet =
        echoOf(Bus::Music, 4000, [](AudioEngine& e) { e.setBusEcho(Bus::Music, 0.05F, 0.5F, 0.25F); });
    const usize at = peakFrame(loud);
    const f32 loudEcho = left(loud, at + kDelay);
    REQUIRE(loudEcho > 0.1F);
    CHECK(left(quiet, at + kDelay) == Approx(0.25F * loudEcho).margin(0.02F * loudEcho));
    // The dry sound does not depend on the share.
    CHECK(left(quiet, at) == Approx(left(loud, at)));
    // An echo on Music is not heard on Effects.
    const std::vector<f32> other =
        echoOf(Bus::Effects, 4000, [](AudioEngine& e) { e.setBusEcho(Bus::Music, 0.05F, 0.5F, 1.0F); });
    CHECK(left(other, at) == Approx(left(loud, at)));
    CHECK(left(other, at + kDelay) == 0.0F);
}

TEST_CASE("AudioEngine: an echo set to 0 is out of the path again", "[audio][engine][echo]") {
    const auto engine = offlineEngine();
    const AudioClip constant = constantClip(0.5F, 48'000);
    engine->setBusEcho(Bus::Effects, 0.1F, 0.5F, 0.5F);
    engine->setBusEcho(Bus::Effects, 0.0F, 0.5F, 0.5F);
    engine->play(constant);
    const std::vector<f32> mix = render(*engine, 2048);
    CHECK(left(mix, 1024) == Approx(0.5F)); // exact: no echo touches it
    CHECK(engine->busEchoDelay(Bus::Effects) == 0.0F);

    // A wet share of 0 is off too.
    engine->setBusEcho(Bus::Effects, 0.1F, 0.5F, 0.0F);
    CHECK(engine->busEchoDelay(Bus::Effects) == 0.0F);
}

TEST_CASE(
    "AudioEngine: the echo's delay, decay and share are kept in range and can change while a voice plays",
    "[audio][engine][echo]") {
    const auto engine = offlineEngine();
    CHECK(engine->busEchoDelay(Bus::Music) == 0.0F);
    engine->setBusEcho(Bus::Music, 0.0001F, 5.0F, 3.0F);
    CHECK(engine->busEchoDelay(Bus::Music) == Approx(0.001F));
    CHECK(engine->busEchoDecay(Bus::Music) == Approx(0.95F));
    CHECK(engine->busEchoWet(Bus::Music) == 1.0F);
    engine->setBusEcho(Bus::Music, 100.0F, -1.0F, 0.5F);
    CHECK(engine->busEchoDelay(Bus::Music) == 2.0F);
    CHECK(engine->busEchoDecay(Bus::Music) == 0.0F);

    const AudioClip clip = sineClip(440.0F, 48'000);
    engine->play(clip, {.loop = true, .bus = Bus::Music});
    engine->setBusEcho(Bus::Music, 0.2F, 0.6F, 0.5F);
    render(*engine, 2048);
    engine->setBusEcho(Bus::Music, 0.05F, 0.3F, 0.5F); // a new delay while it plays
    engine->setBusEcho(Bus::Music, 0.05F, 0.4F, 0.7F); // the same delay, a new decay and share
    const std::vector<f32> mix = render(*engine, 4096);
    CHECK_FALSE(isSilent(mix));
    for (const f32 sample : mix) {
        CHECK(std::isfinite(sample));
    }
}

TEST_CASE("AudioEngine: voices lists the playing voices, the oldest first, with their settings",
          "[audio][engine]") {
    const auto engine = offlineEngine();
    CHECK(engine->voices().empty());
    const AudioClip clip = constantClip(0.5F, 48'000); // one second
    const VoiceHandle music =
        engine->play(clip, {.volume = 0.5F, .pitch = 2.0F, .loop = true, .bus = Bus::Music, .priority = 200});
    const VoiceHandle effect = engine->play(clip, {.spatial = true});
    const AudioClip shortClip = constantClip(0.5F, 100);
    engine->play(shortClip); // ends within the first render

    render(*engine, 4800);
    const std::vector<VoiceInfo> voices = engine->voices();
    REQUIRE(voices.size() == 2); // the short one has ended
    CHECK(voices[0].handle == music);
    CHECK(voices[0].bus == Bus::Music);
    CHECK(voices[0].volume == Approx(0.5F));
    CHECK(voices[0].pitch == Approx(2.0F));
    CHECK(voices[0].priority == 200);
    CHECK(voices[0].loop);
    CHECK_FALSE(voices[0].spatial);
    CHECK(voices[0].seconds > 0.0F);
    CHECK(voices[0].length == Approx(1.0F).margin(0.05));
    CHECK(voices[1].handle == effect);
    CHECK(voices[1].bus == Bus::Effects);
    CHECK(voices[1].spatial);
    CHECK_FALSE(voices[1].loop);

    engine->stop(music);
    REQUIRE(engine->voices().size() == 1);
    CHECK(engine->voices()[0].handle == effect);
}

// ---- a reverb on a bus (#831) ---------------------------------------------------------------------------

namespace {

// The energy (sum of squares) of the left channel from frame `from` to frame `to`.
f32 energyBetween(const std::vector<f32>& mix, usize from, usize to) {
    f32 sum = 0.0F;
    for (usize frame = from; frame < to; ++frame) {
        sum += left(mix, frame) * left(mix, frame);
    }
    return sum;
}

// An impulse played on `bus` after `setBusReverb(bus, room, damping, wet)`, `frames` frames of it.
std::vector<f32> reverbOf(Bus bus, usize frames, f32 room, f32 damping, f32 wet) {
    return echoOf(bus, frames, [&](AudioEngine& e) { e.setBusReverb(bus, room, damping, wet); });
}

} // namespace

TEST_CASE("AudioEngine: a reverb gives a bus a tail after the clip ended and leaves the dry sound alone",
          "[audio][engine][reverb]") {
    const std::vector<f32> dry = echoOf(Bus::Effects, 48'000, [](AudioEngine&) {});
    const std::vector<f32> mix = reverbOf(Bus::Effects, 48'000, 0.7F, 0.3F, 1.0F);
    const usize at = peakFrame(dry);
    REQUIRE(left(dry, at) > 0.1F);
    // The dry sound is as it was, and nothing else comes before the first comb filter returns (1116 frames
    // at 44.1 kHz).
    CHECK(left(mix, at) == Approx(left(dry, at)));
    CHECK(left(mix, at + 800) == 0.0F);
    // After that the clip is long over and the reverb is still sounding; the dry sound is silent.
    CHECK(energyBetween(dry, at + 1000, 48'000) == 0.0F);
    CHECK(energyBetween(mix, at + 1000, 48'000) > 0.001F);
    // Both channels have it.
    f32 right = 0.0F;
    for (usize frame = at + 1000; frame < 48'000; ++frame) {
        right += mix[(frame * 2) + 1] * mix[(frame * 2) + 1];
    }
    CHECK(right > 0.001F);
}

TEST_CASE("AudioEngine: a bigger room has a longer tail and more damping a duller and quieter one",
          "[audio][engine][reverb]") {
    // The energy of the second half of the first two seconds.
    const auto tail = [](f32 room, f32 damping) {
        return energyBetween(reverbOf(Bus::Music, 96'000, room, damping, 1.0F), 48'000, 96'000);
    };
    const f32 small = tail(0.0F, 0.0F);
    const f32 hall = tail(1.0F, 0.0F);
    CHECK(hall > 10.0F * small);
    CHECK(tail(0.8F, 1.0F) < 0.8F * tail(0.8F, 0.0F));
}

TEST_CASE("AudioEngine: a reverb always dies away, even in the biggest room", "[audio][engine][reverb]") {
    const std::vector<f32> mix = reverbOf(Bus::Effects, 288'000, 1.0F, 0.0F, 1.0F); // 6 s
    const f32 early = energyBetween(mix, 24'000, 72'000);
    const f32 late = energyBetween(mix, 240'000, 288'000);
    REQUIRE(early > 0.0F);
    CHECK(late < 0.5F * early);
}

TEST_CASE("AudioEngine: the wet share sets how loud the reverb is, and it belongs to its bus",
          "[audio][engine][reverb]") {
    const std::vector<f32> loud = reverbOf(Bus::Music, 24'000, 0.7F, 0.3F, 1.0F);
    const std::vector<f32> half = reverbOf(Bus::Music, 24'000, 0.7F, 0.3F, 0.5F);
    const f32 loudEnergy = energyBetween(loud, 2000, 24'000);
    REQUIRE(loudEnergy > 0.0F);
    CHECK(energyBetween(half, 2000, 24'000) == Approx(0.25F * loudEnergy).epsilon(0.02));
    // A reverb on Music is not heard on Effects.
    const std::vector<f32> other =
        echoOf(Bus::Effects, 24'000, [](AudioEngine& e) { e.setBusReverb(Bus::Music, 0.7F, 0.3F, 1.0F); });
    CHECK(energyBetween(other, 2000, 24'000) == 0.0F);
}

TEST_CASE("AudioEngine: a reverb set to off is out of the path again, and its values are kept in range",
          "[audio][engine][reverb]") {
    const auto engine = offlineEngine();
    engine->setBusReverb(Bus::Effects, 0.5F, 0.5F, 0.5F);
    engine->setBusReverb(Bus::Effects, 0.5F, 0.5F, 0.0F);
    engine->play(constantClip(0.5F, 48'000));
    const std::vector<f32> mix = render(*engine, 2048);
    CHECK(left(mix, 1024) == Approx(0.5F)); // exact: no reverb touches it
    CHECK(engine->busReverbWet(Bus::Effects) == 0.0F);

    engine->setBusReverb(Bus::Music, 3.0F, -1.0F, 7.0F);
    CHECK(engine->busReverbRoomSize(Bus::Music) == 1.0F);
    CHECK(engine->busReverbDamping(Bus::Music) == 0.0F);
    CHECK(engine->busReverbWet(Bus::Music) == 1.0F);
    engine->setBusReverb(Bus::Music, -3.0F, 4.0F, -7.0F);
    CHECK(engine->busReverbRoomSize(Bus::Music) == 0.0F);
    CHECK(engine->busReverbDamping(Bus::Music) == 1.0F);
    CHECK(engine->busReverbWet(Bus::Music) == 0.0F);
}

TEST_CASE("AudioEngine: a reverb can change while the bus plays", "[audio][engine][reverb]") {
    const auto engine = offlineEngine();
    engine->play(constantClip(0.5F, 48'000), {.bus = Bus::Effects});
    engine->setBusReverb(Bus::Effects, 0.5F, 0.5F, 0.2F);
    static_cast<void>(render(*engine, 4096));
    engine->setBusReverb(Bus::Effects, 0.9F, 0.1F, 0.6F);
    const std::vector<f32> mix = render(*engine, 4096);
    for (usize frame = 0; frame < 4096; ++frame) {
        REQUIRE(std::isfinite(left(mix, frame)));
    }
    CHECK(engine->busReverbRoomSize(Bus::Effects) == Approx(0.9F));
}

// ---- a compressor on a bus (#833) -----------------------------------------------------------------------

namespace {

// A mono clip of `loud` frames of `first` followed by `quiet` frames of `second`.
AudioClip twoLevelClip(f32 first, usize loud, f32 second, usize quiet) {
    std::vector<f32> samples(loud, first);
    samples.insert(samples.end(), quiet, second);
    return *AudioClip::create(kRate, 1, samples);
}

// The left channel of `frames` frames of `clip` on Music, after `settings` were set.
std::vector<f32> compressedOf(const AudioClip& clip, usize frames, const CompressorSettings& settings) {
    const auto engine = offlineEngine();
    engine->setBusCompressor(Bus::Music, settings);
    REQUIRE_FALSE(engine->play(clip, {.bus = Bus::Music}).isNull());
    return render(*engine, frames);
}

} // namespace

TEST_CASE("AudioEngine: a compressor turns down what is over the threshold by the ratio and leaves the rest",
          "[audio][engine][compressor]") {
    const AudioClip constant = constantClip(0.5F, 48'000);
    // 0.5 is -6.02 dB, 14 dB over -20; at 4 : 1 that is cut by 10.48 dB.
    const std::vector<f32> over =
        compressedOf(constant, 24'000, {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.001F});
    CHECK(left(over, 20'000) == Approx(0.5F * std::pow(10.0F, -10.4845F / 20.0F)).margin(0.003F));
    // The same level under the threshold is not changed, and the makeup gain comes on top.
    const std::vector<f32> under =
        compressedOf(constant, 24'000, {.thresholdDb = -3.0F, .ratio = 4.0F, .attackSeconds = 0.001F});
    CHECK(left(under, 20'000) == Approx(0.5F).margin(0.001F));
    const std::vector<f32> makeup = compressedOf(
        constant, 24'000, {.thresholdDb = -3.0F, .ratio = 4.0F, .attackSeconds = 0.001F, .makeupDb = 6.0F});
    CHECK(left(makeup, 20'000) == Approx(0.5F * 1.9953F).margin(0.003F));
    // A higher ratio cuts more.
    const std::vector<f32> hard =
        compressedOf(constant, 24'000, {.thresholdDb = -20.0F, .ratio = 20.0F, .attackSeconds = 0.001F});
    CHECK(left(hard, 20'000) < left(over, 20'000));
}

TEST_CASE("AudioEngine: the attack and the release set how fast the reduction comes and goes",
          "[audio][engine][compressor]") {
    // Half a second at 0.5, then 0.05 (under the threshold).
    const AudioClip clip = twoLevelClip(0.5F, 24'000, 0.05F, 48'000);
    // The attack: 50 ms into the loud sound a fast compressor is already down, a slow one has hardly moved.
    const std::vector<f32> fast =
        compressedOf(clip, 40'000, {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.001F});
    const std::vector<f32> slow =
        compressedOf(clip, 40'000, {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.5F});
    CHECK(left(fast, 2400) < 0.2F);
    CHECK(left(slow, 2400) > 0.4F);
    // The release: 100 ms after the sound dropped, a short release has let go, a long one has not.
    const std::vector<f32> quick = compressedOf(
        clip, 40'000,
        {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.001F, .releaseSeconds = 0.01F});
    const std::vector<f32> long5 =
        compressedOf(clip, 40'000,
                     {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.001F, .releaseSeconds = 2.0F});
    CHECK(left(quick, 24'000 + 4800) == Approx(0.05F).margin(0.002F));
    CHECK(left(long5, 24'000 + 4800) < 0.025F);
}

TEST_CASE("AudioEngine: a compressor belongs to its bus", "[audio][engine][compressor]") {
    const AudioClip constant = constantClip(0.5F, 48'000);
    const auto engine = offlineEngine();
    engine->setBusCompressor(Bus::Music, {.thresholdDb = -30.0F, .ratio = 10.0F, .attackSeconds = 0.001F});
    engine->play(constant, {.bus = Bus::Effects});
    const std::vector<f32> mix = render(*engine, 8192);
    CHECK(left(mix, 6000) == Approx(0.5F)); // exact: Effects has none
}

TEST_CASE("AudioEngine: a compressor set to off is out of the path again, and its values are kept in range",
          "[audio][engine][compressor]") {
    const auto engine = offlineEngine();
    CHECK(engine->busCompressor(Bus::Effects) == CompressorSettings{});
    engine->setBusCompressor(Bus::Effects, {.thresholdDb = -20.0F, .ratio = 4.0F});
    engine->setBusCompressor(Bus::Effects, {.thresholdDb = -20.0F, .ratio = 1.0F});
    engine->play(constantClip(0.5F, 48'000));
    const std::vector<f32> mix = render(*engine, 2048);
    CHECK(left(mix, 1024) == Approx(0.5F)); // exact: no compressor touches it
    CHECK(engine->busCompressor(Bus::Effects).ratio == 1.0F);

    engine->setBusCompressor(Bus::Music, {.thresholdDb = -100.0F,
                                          .ratio = 99.0F,
                                          .attackSeconds = -1.0F,
                                          .releaseSeconds = 100.0F,
                                          .makeupDb = 99.0F});
    const CompressorSettings high = engine->busCompressor(Bus::Music);
    CHECK(high.thresholdDb == -60.0F);
    CHECK(high.ratio == 20.0F);
    CHECK(high.attackSeconds == 0.0F);
    CHECK(high.releaseSeconds == 5.0F);
    CHECK(high.makeupDb == 24.0F);
    engine->setBusCompressor(Bus::Music, {.thresholdDb = 9.0F,
                                          .ratio = 0.1F,
                                          .attackSeconds = 9.0F,
                                          .releaseSeconds = 0.0F,
                                          .makeupDb = -99.0F});
    const CompressorSettings low = engine->busCompressor(Bus::Music);
    CHECK(low.thresholdDb == 0.0F);
    CHECK(low.ratio == 1.0F);
    CHECK(low.attackSeconds == 1.0F);
    CHECK(low.releaseSeconds == 0.001F);
    CHECK(low.makeupDb == -24.0F);
}

TEST_CASE("AudioEngine: a compressor can change while the bus plays", "[audio][engine][compressor]") {
    const auto engine = offlineEngine();
    engine->play(constantClip(0.5F, 96'000), {.bus = Bus::Effects});
    engine->setBusCompressor(Bus::Effects, {.thresholdDb = -20.0F, .ratio = 4.0F, .attackSeconds = 0.001F});
    static_cast<void>(render(*engine, 8192));
    engine->setBusCompressor(Bus::Effects, {.thresholdDb = -10.0F, .ratio = 2.0F, .attackSeconds = 0.001F});
    const std::vector<f32> mix = render(*engine, 24'000);
    for (usize frame = 0; frame < 24'000; ++frame) {
        REQUIRE(std::isfinite(left(mix, frame)));
    }
    // 0.5 is 3.98 dB over -10 at 2 : 1: cut by 1.99 dB.
    CHECK(left(mix, 23'000) == Approx(0.5F * std::pow(10.0F, -1.99F / 20.0F)).margin(0.004F));
}
