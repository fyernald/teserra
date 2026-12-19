// The AudioMixer (#706) on the offline output: bus fades, snapshots with mutes, voice crossfades and a fade
// out, checked on the samples that come out.

#include <teserra/audio/mixer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

using namespace teserra;
using namespace teserra::audio;
using Catch::Approx;

namespace {

constexpr u32 kRate = 48'000;
constexpr usize kBlock = 480; // 10 ms: the mixer is updated between blocks, as the App does between frames

std::unique_ptr<AudioEngine> offlineEngine() {
    auto engine = AudioEngine::create({.output = Output::Offline, .maxVoices = 8});
    REQUIRE(engine.has_value());
    return std::move(*engine);
}

// A mono clip of four seconds of `value`.
AudioClip constantClip(f32 value) {
    const std::vector<f32> samples(static_cast<usize>(kRate) * 4U, value);
    return *AudioClip::create(kRate, 1, samples);
}

// The level of the left channel in the middle of the next block.
f32 renderBlock(AudioEngine& engine) {
    std::vector<f32> mix(kBlock * 2);
    engine.render(mix);
    return mix[kBlock];
}

} // namespace

TEST_CASE("decibels and gains convert both ways, with silence at -80 dB", "[audio][mixer]") {
    CHECK(decibelsToGain(0.0F) == Approx(1.0F));
    CHECK(decibelsToGain(-6.0206F) == Approx(0.5F).epsilon(0.001));
    CHECK(decibelsToGain(20.0F) == Approx(10.0F));
    CHECK(decibelsToGain(-80.0F) == 0.0F);
    CHECK(decibelsToGain(-120.0F) == 0.0F);
    CHECK(gainToDecibels(1.0F) == Approx(0.0F));
    CHECK(gainToDecibels(0.5F) == Approx(-6.0206F).epsilon(0.001));
    CHECK(gainToDecibels(0.0F) == -80.0F);
    CHECK(gainToDecibels(decibelsToGain(-12.0F)) == Approx(-12.0F));
}

TEST_CASE("AudioMixer: a bus fade moves smoothly from where it is to the target", "[audio][mixer]") {
    const auto engine = offlineEngine();
    AudioMixer mixer;
    mixer.fadeBus(Bus::Music, 0.0F, 1.0F);
    CHECK(mixer.fading());
    mixer.update(*engine, 0.25F);
    const f32 quarter = engine->busVolume(Bus::Music);
    mixer.update(*engine, 0.25F);
    CHECK(engine->busVolume(Bus::Music) ==
          Approx(0.5F));   // half of the time, half of the way (a smooth curve)
    CHECK(quarter > 0.5F); // slow at the start: more than the straight line's 0.75
    CHECK(quarter < 1.0F);
    mixer.update(*engine, 0.5F);
    CHECK(engine->busVolume(Bus::Music) == Approx(0.0F));
    CHECK_FALSE(mixer.fading());
    CHECK(engine->busVolume(Bus::Effects) == Approx(1.0F)); // the other buses did not move
    // A new fade starts from where the bus is.
    mixer.fadeBusDecibels(Bus::Music, -6.0206F, 0.0F);
    mixer.update(*engine, 0.0F);
    CHECK(engine->busVolume(Bus::Music) == Approx(0.5F).epsilon(0.001));
    CHECK(mixer.gain(Bus::Music) == Approx(0.5F).epsilon(0.001));
}

TEST_CASE(
    "AudioMixer: a snapshot blends every bus, and its mutes come at the end and are lifted at the start",
    "[audio][mixer]") {
    const auto engine = offlineEngine();
    AudioMixer mixer;
    mixer.defineSnapshot("underwater", {.gains = {1.0F, 0.2F, 0.5F}});
    mixer.defineSnapshot("silent music", {.gains = {1.0F, 0.0F, 1.0F}, .muted = {false, true, false}});
    CHECK(mixer.hasSnapshot("underwater"));
    CHECK_FALSE(mixer.transitionTo("nowhere", 1.0F));

    REQUIRE(mixer.transitionTo("underwater", 1.0F));
    mixer.update(*engine, 1.0F);
    CHECK(engine->busVolume(Bus::Music) == Approx(0.2F));
    CHECK(engine->busVolume(Bus::Effects) == Approx(0.5F));
    CHECK(engine->busVolume(Bus::Master) == Approx(1.0F));

    REQUIRE(mixer.transitionTo("silent music", 1.0F));
    mixer.update(*engine, 0.5F);
    CHECK_FALSE(engine->isBusMuted(Bus::Music)); // still fading, so still heard
    mixer.update(*engine, 0.5F);
    CHECK(engine->isBusMuted(Bus::Music)); // muted when it ended

    REQUIRE(mixer.transitionTo("underwater", 1.0F));
    mixer.update(*engine, 0.01F);
    CHECK_FALSE(engine->isBusMuted(Bus::Music)); // lifted as the transition starts, so the fade up is heard
    mixer.update(*engine, 1.0F);
    CHECK(engine->busVolume(Bus::Music) == Approx(0.2F));
}

TEST_CASE("AudioMixer: crossfading two voices has no step and keeps the loudness", "[audio][mixer]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F);
    const VoiceHandle outgoing = engine->play(clip, {.volume = 1.0F, .loop = true});
    const VoiceHandle incoming = engine->play(clip, {.volume = 1.0F, .loop = true});
    AudioMixer mixer;
    mixer.crossfade(*engine, outgoing, incoming, 1.0F);
    CHECK(engine->volume(incoming) == Approx(0.0F)); // it comes in from silence
    std::vector<f32> levels;
    for (int block = 0; block < 100; ++block) { // one second in 10 ms blocks
        mixer.update(*engine, 0.01F);
        levels.push_back(renderBlock(*engine));
    }
    f32 biggestStep = 0.0F;
    for (usize index = 1; index < levels.size(); ++index) {
        biggestStep = std::max(biggestStep, std::abs(levels[index] - levels[index - 1]));
    }
    // Two equal clips of 0.5 with equal-power gains: the sum is about 0.5 * (sin + cos), between 0.5 and
    // 0.707.
    CHECK(biggestStep < 0.02F); // no step
    for (const f32 level : levels) {
        CHECK(level >= 0.49F);
        CHECK(level <= 0.71F);
    }
    CHECK(levels.back() == Approx(0.5F).margin(0.01)); // the incoming alone at its own volume
    mixer.update(*engine, 0.02F); // a little over the second: the sum of a hundred 0.01 is a hair short
    engine->update();
    CHECK_FALSE(engine->isPlaying(outgoing)); // the outgoing was stopped
    CHECK(engine->isPlaying(incoming));
    CHECK_FALSE(mixer.fading());
}

TEST_CASE("AudioMixer: crossfadeTo starts the new voice silent, so nothing of it plays before the fade",
          "[audio][mixer]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F);
    const VoiceHandle outgoing = engine->play(clip, {.volume = 1.0F, .loop = true});
    AudioMixer mixer;
    const VoiceHandle incoming = mixer.crossfadeTo(
        *engine, outgoing, clip, {.volume = 0.8F, .loop = true, .volumeVariation = 0.5F}, 1.0F);
    REQUIRE(engine->isPlaying(incoming));
    CHECK(engine->volume(incoming) == Approx(0.0F));
    CHECK(renderBlock(*engine) == Approx(0.5F).margin(0.001)); // before any update: the outgoing alone
    std::vector<f32> levels;
    for (int block = 0; block < 102; ++block) { // a little over the second, in 10 ms blocks
        mixer.update(*engine, 0.01F);
        levels.push_back(renderBlock(*engine));
    }
    f32 biggestStep = 0.0F;
    for (usize index = 1; index < levels.size(); ++index) {
        biggestStep = std::max(biggestStep, std::abs(levels[index] - levels[index - 1]));
    }
    CHECK(biggestStep < 0.02F);
    CHECK(engine->volume(incoming) == Approx(0.8F)); // params.volume, without the variation
    CHECK(levels.back() == Approx(0.4F).margin(0.01));
    engine->update();
    CHECK_FALSE(engine->isPlaying(outgoing));
    CHECK_FALSE(mixer.fading());
}

TEST_CASE("AudioMixer: crossfadeTo from nothing fades in, and a clip that does not play leaves the old voice",
          "[audio][mixer]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(0.5F);
    AudioMixer mixer;
    const VoiceHandle first = mixer.crossfadeTo(*engine, VoiceHandle{}, clip, {.loop = true}, 0.5F);
    REQUIRE(engine->isPlaying(first));
    CHECK(engine->volume(first) == Approx(0.0F));
    mixer.update(*engine, 0.6F);
    CHECK(engine->volume(first) == Approx(1.0F));

    const VoiceHandle none = mixer.crossfadeTo(*engine, first, AudioClip{}, {.loop = true}, 0.5F);
    CHECK(none.isNull());
    CHECK_FALSE(mixer.fading()); // the old voice is not faded out for a voice that never started
    mixer.update(*engine, 0.6F);
    CHECK(engine->isPlaying(first));
    CHECK(engine->volume(first) == Approx(1.0F));
}

TEST_CASE("AudioMixer: a voice fades to a volume, a fade out stops it, and a gone voice is dropped",
          "[audio][mixer]") {
    const auto engine = offlineEngine();
    const AudioClip clip = constantClip(1.0F);
    const VoiceHandle voice = engine->play(clip, {.volume = 1.0F, .loop = true});
    AudioMixer mixer;
    mixer.fadeVoice(*engine, voice, 0.5F, 1.0F);
    mixer.update(*engine, 1.0F);
    CHECK(engine->volume(voice) == Approx(0.5F));
    CHECK(engine->isPlaying(voice));
    mixer.fadeVoice(*engine, voice, 0.0F, 0.5F, true);
    mixer.update(*engine, 0.25F);
    CHECK(engine->isPlaying(voice));
    mixer.update(*engine, 0.25F);
    CHECK_FALSE(engine->isPlaying(voice)); // stopped at the end of the fade out
    CHECK_FALSE(mixer.fading());

    // A voice stopped by something else while it fades does not leave a fade behind.
    const VoiceHandle other = engine->play(clip, {.volume = 1.0F, .loop = true});
    mixer.fadeVoice(*engine, other, 0.0F, 5.0F);
    engine->stop(other);
    mixer.update(*engine, 0.1F);
    CHECK_FALSE(mixer.fading());
    // A null handle is skipped.
    mixer.fadeVoice(*engine, VoiceHandle{}, 0.0F, 1.0F);
    mixer.crossfade(*engine, VoiceHandle{}, VoiceHandle{}, 1.0F);
    CHECK_FALSE(mixer.fading());
}

namespace {

// A mono sine of `frequency` Hz, four seconds long.
AudioClip sineClip(f32 frequency) {
    std::vector<f32> samples(static_cast<usize>(kRate) * 4U);
    for (usize index = 0; index < samples.size(); ++index) {
        const f32 phase = 2.0F * std::numbers::pi_v<f32> * frequency * static_cast<f32>(index);
        samples[index] = std::sin(phase / static_cast<f32>(kRate));
    }
    return *AudioClip::create(kRate, 1, samples);
}

// The largest sample of the next `blocks` blocks of the left channel: for a sine, its level.
f32 peakOf(AudioEngine& engine, usize blocks = 2) {
    std::vector<f32> mix(kBlock * 2 * blocks);
    engine.render(mix);
    f32 peak = 0.0F;
    for (usize frame = 0; frame < kBlock * blocks; ++frame) {
        peak = std::max(peak, std::abs(mix[frame * 2]));
    }
    return peak;
}

} // namespace

TEST_CASE("AudioMixer: a low-pass sweep closes evenly in pitch and ends muffled", "[audio][mixer][filter]") {
    const auto engine = offlineEngine();
    const AudioClip tone = sineClip(8000.0F);
    engine->play(tone, {.bus = Bus::Effects});
    AudioMixer mixer;
    CHECK(mixer.lowPass(Bus::Effects) == AudioMixer::kOpenCutoffHz);
    CHECK(peakOf(*engine) > 0.8F); // no filter yet

    mixer.fadeBusLowPass(Bus::Effects, 500.0F, 1.0F);
    CHECK(mixer.fading());
    f32 previous = AudioMixer::kOpenCutoffHz;
    for (int block = 0; block < 101; ++block) { // one second in 10 ms steps, and a step more for rounding
        mixer.update(*engine, 0.01F);
        peakOf(*engine, 1);
        const f32 cutoff = mixer.lowPass(Bus::Effects);
        CHECK(cutoff <= previous + 0.01F); // it only closes
        previous = cutoff;
        if (block == 49) {
            // Half way along the curve is half way in pitch: the geometric middle of 20 kHz and 500 Hz.
            CHECK(cutoff == Approx(std::sqrt(AudioMixer::kOpenCutoffHz * 500.0F)).epsilon(0.05));
        }
    }
    CHECK_FALSE(mixer.fading());
    CHECK(mixer.lowPass(Bus::Effects) == Approx(500.0F));
    CHECK(engine->busLowPass(Bus::Effects) == Approx(500.0F));
    peakOf(*engine); // let the filter settle
    CHECK(peakOf(*engine) < 0.02F);

    // Opened again: the filter ends up off and the tone is back.
    mixer.fadeBusLowPass(Bus::Effects, 0.0F, 0.5F);
    for (int block = 0; block < 60; ++block) {
        mixer.update(*engine, 0.01F);
        peakOf(*engine, 1);
    }
    CHECK_FALSE(mixer.fading());
    CHECK(engine->busLowPass(Bus::Effects) == 0.0F);
    CHECK(peakOf(*engine) > 0.8F);
}

TEST_CASE("AudioMixer: a snapshot carries a low-pass, and a snapshot without one opens it again",
          "[audio][mixer][filter]") {
    const auto engine = offlineEngine();
    const AudioClip tone = sineClip(8000.0F);
    engine->play(tone, {.bus = Bus::Music});
    AudioMixer mixer;
    mixer.defineSnapshot("underwater", {.gains = {1.0F, 0.5F, 0.5F}, .lowPass = {0.0F, 400.0F, 400.0F}});
    mixer.defineSnapshot("normal", {});

    REQUIRE(mixer.transitionTo("underwater", 0.0F));
    mixer.update(*engine, 0.01F);
    CHECK(engine->busLowPass(Bus::Music) == Approx(400.0F));
    CHECK(engine->busLowPass(Bus::Effects) == Approx(400.0F));
    CHECK(engine->busLowPass(Bus::Master) == 0.0F);
    peakOf(*engine);
    CHECK(peakOf(*engine) < 0.02F);

    REQUIRE(mixer.transitionTo("normal", 0.2F));
    for (int block = 0; block < 30; ++block) {
        mixer.update(*engine, 0.01F);
        peakOf(*engine, 1);
    }
    CHECK(engine->busLowPass(Bus::Music) == 0.0F);
    CHECK(engine->busLowPass(Bus::Effects) == 0.0F);
    CHECK(peakOf(*engine) > 0.8F);

    // A transition between snapshots with no filter never makes one.
    const auto quiet = offlineEngine();
    AudioMixer other;
    other.defineSnapshot("a", {});
    other.defineSnapshot("b", {.gains = {0.5F, 1.0F, 1.0F}});
    other.transitionTo("b", 0.1F);
    for (int block = 0; block < 15; ++block) {
        other.update(*quiet, 0.01F);
    }
    CHECK(quiet->busLowPass(Bus::Music) == 0.0F);
}

TEST_CASE("AudioMixer: a reverb fades in along the smooth curve, keeps the room and ends off when faded out",
          "[audio][mixer][reverb]") {
    const auto engine = offlineEngine();
    engine->setBusReverb(Bus::Effects, 0.8F, 0.3F, 0.0F); // the room, with the reverb off
    AudioMixer mixer;
    CHECK(mixer.reverb(Bus::Effects) == 0.0F);

    mixer.fadeBusReverb(Bus::Effects, 0.6F, 1.0F);
    CHECK(mixer.fading());
    f32 previous = 0.0F;
    for (int block = 0; block < 101; ++block) {
        mixer.update(*engine, 0.01F);
        const f32 wet = mixer.reverb(Bus::Effects);
        CHECK(wet >= previous - 0.0001F); // it only rises
        previous = wet;
        CHECK(engine->busReverbWet(Bus::Effects) == Approx(wet));
        if (block == 49) {
            CHECK(wet == Approx(0.3F).margin(0.02F)); // half way along the curve is half way
        }
    }
    CHECK_FALSE(mixer.fading());
    CHECK(engine->busReverbWet(Bus::Effects) == Approx(0.6F));
    CHECK(engine->busReverbRoomSize(Bus::Effects) == Approx(0.8F));
    CHECK(engine->busReverbDamping(Bus::Effects) == Approx(0.3F));

    mixer.fadeBusReverb(Bus::Effects, 0.0F, 0.5F);
    for (int block = 0; block < 60; ++block) {
        mixer.update(*engine, 0.01F);
    }
    CHECK_FALSE(mixer.fading());
    CHECK(engine->busReverbWet(Bus::Effects) == 0.0F);
    CHECK(engine->busReverbRoomSize(Bus::Effects) == Approx(0.8F));
}

TEST_CASE("AudioMixer: a snapshot carries a reverb, and a snapshot without one takes it out again",
          "[audio][mixer][reverb]") {
    const auto engine = offlineEngine();
    engine->setBusReverb(Bus::Music, 0.9F, 0.2F, 0.0F);
    AudioMixer mixer;
    mixer.defineSnapshot("cave", {.reverb = {0.0F, 0.5F, 0.25F}});
    mixer.defineSnapshot("outside", {});

    REQUIRE(mixer.transitionTo("cave", 0.0F));
    mixer.update(*engine, 0.01F);
    CHECK(engine->busReverbWet(Bus::Music) == Approx(0.5F));
    CHECK(engine->busReverbWet(Bus::Effects) == Approx(0.25F));
    CHECK(engine->busReverbWet(Bus::Master) == 0.0F);
    CHECK(engine->busReverbRoomSize(Bus::Music) == Approx(0.9F));

    REQUIRE(mixer.transitionTo("outside", 0.2F));
    for (int block = 0; block < 30; ++block) {
        mixer.update(*engine, 0.01F);
    }
    CHECK(engine->busReverbWet(Bus::Music) == 0.0F);
    CHECK(engine->busReverbWet(Bus::Effects) == 0.0F);
    CHECK_FALSE(mixer.fading());

    // A transition between snapshots with no reverb never makes one.
    const auto quiet = offlineEngine();
    AudioMixer other;
    other.defineSnapshot("a", {});
    other.defineSnapshot("b", {.gains = {0.5F, 1.0F, 1.0F}});
    other.transitionTo("b", 0.1F);
    for (int block = 0; block < 15; ++block) {
        other.update(*quiet, 0.01F);
    }
    CHECK(quiet->busReverbWet(Bus::Music) == 0.0F);
    CHECK(other.reverb(Bus::Music) == 0.0F);
}
