// Mixer (#593, docs/architecture/audio.md#the-mixer): two music tracks that crossfade without a click, and a
// snapshot that turns the whole mix into an underwater one and back. Both tracks and the blip are made in
// code, so the example needs no sound files.
//
//   C        crossfade to the other track (two seconds, equal-power curves)
//   U        into or out of the underwater snapshot (music and effects quieter and muffled)
//   Space    a blip on the Effects bus, to hear the snapshot on the effects too
//   Esc      quit
//
//   teserra_mixer                                  until Escape or close
//   teserra_mixer --autoplay --frames 240          smoke run: crossfades and switches the mix by itself
//
// The engine's Audio window in the debug UI (backtick) shows the buses and the two voices while they fade.

#include <teserra/teserra.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra::prelude;
namespace audio = teserra::audio;

namespace {

constexpr u32 kRate = 22'050;
constexpr f32 kCrossfadeSeconds = 2.0F;
constexpr f32 kSnapshotSeconds = 0.8F;
constexpr f32 kMusicVolume = 0.6F;

enum class Wave : u8 {
    Triangle,
    Square,
};

// The frequency of the note `semitones` above A4.
f32 note(int semitones) {
    return 440.0F * std::pow(2.0F, static_cast<f32>(semitones) / 12.0F);
}

// Adds a note to `samples`: a 5 ms attack and a decay to silence at its end, so a loop of whole notes has no
// step where it wraps.
void addNote(std::span<f32> samples, f32 start, f32 length, f32 hz, f32 volume, Wave wave) {
    const auto first = static_cast<usize>(start * static_cast<f32>(kRate));
    const auto count = static_cast<usize>(length * static_cast<f32>(kRate));
    const f32 attack = 0.005F * static_cast<f32>(kRate);
    for (usize i = 0; i < count && first + i < samples.size(); ++i) {
        const f32 phase = std::fmod(static_cast<f32>(i) * hz / static_cast<f32>(kRate), 1.0F);
        const f32 shape = wave == Wave::Square
                              ? (phase < 0.5F ? 1.0F : -1.0F)
                              : (phase < 0.5F ? (4.0F * phase) - 1.0F : 3.0F - (4.0F * phase));
        const f32 left = 1.0F - (static_cast<f32>(i) / static_cast<f32>(count));
        const f32 envelope = std::min(1.0F, static_cast<f32>(i) / attack) * left * left;
        samples[first + i] += volume * envelope * shape;
    }
}

// Four seconds of a bright arpeggio in C major over a bass, in eighths.
AudioClip dayTrack() {
    std::vector<f32> samples(static_cast<usize>(4 * kRate));
    // C5 E5 G5 C6 up and down, then the same on F5 A5 C6 F6.
    constexpr std::array kArpeggio{3, 7, 10, 15, 10, 7, 3, 7, 8, 12, 15, 20, 15, 12, 8, 12};
    for (usize step = 0; step < kArpeggio.size(); ++step) {
        addNote(samples, 0.25F * static_cast<f32>(step), 0.25F, note(kArpeggio[step]), 0.18F, Wave::Triangle);
    }
    addNote(samples, 0.0F, 2.0F, note(-21), 0.3F, Wave::Triangle); // C3
    addNote(samples, 2.0F, 2.0F, note(-28), 0.3F, Wave::Triangle); // F2
    return *AudioClip::create(kRate, 1, samples);
}

// Four seconds of a slow, low line in A minor over a soft square pad, in quarters.
AudioClip nightTrack() {
    std::vector<f32> samples(static_cast<usize>(4 * kRate));
    constexpr std::array kLine{-12, -14, -17, -19, -21, -19, -17, -14}; // A3 G3 E3 D3 C3 D3 E3 G3
    for (usize step = 0; step < kLine.size(); ++step) {
        addNote(samples, 0.5F * static_cast<f32>(step), 0.5F, note(kLine[step]), 0.22F, Wave::Triangle);
    }
    addNote(samples, 0.0F, 4.0F, note(-24), 0.08F, Wave::Square); // A2, held
    return *AudioClip::create(kRate, 1, samples);
}

AudioClip blip() {
    std::vector<f32> samples(static_cast<usize>(kRate / 6));
    addNote(samples, 0.0F, 1.0F / 6.0F, note(12), 0.3F, Wave::Square);
    return *AudioClip::create(kRate, 1, samples);
}

Entity addLine(Scene& level, Vec3 position, f32 size, Color color, std::string text) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = position});
    level.add<Text>(entity, Text{.text = std::move(text), .size = size, .color = color});
    return entity;
}

// What the demo plays and shows.
struct Demo {
    audio::VoiceHandle music;
    bool night = false;
    bool underwater = false;
    f32 crossfadeLeft = 0.0F; // a crossfade runs to its end before the next one
};

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: mixer", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    audio::AudioEngine& engine = app.audio();
    const AudioClip day = dayTrack();
    const AudioClip night = nightTrack();
    const AudioClip effect = blip();
    const audio::PlayParams musicParams{.volume = kMusicVolume, .loop = true, .bus = audio::Bus::Music};

    AudioMixer mixer;
    mixer.defineSnapshot("normal", {});
    // Master, Music, Effects: the music and the effects quieter, and both muffled below a few hundred Hz.
    mixer.defineSnapshot("underwater", {.gains = {1.0F, 0.6F, 0.5F}, .lowPass = {0.0F, 450.0F, 700.0F}});

    Scene& level = app.scenes().create("mixer");
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F},
                                     .clearColor = {.r = 0.05F, .g = 0.09F, .b = 0.13F, .a = 1.0F}});
    const Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    const Color gray{.r = 0.6F, .g = 0.65F, .b = 0.75F, .a = 1.0F};
    addLine(level, {-8.5F, 3.6F, 0.0F}, 1.0F, white, "Mixer");
    const Entity musicLine = addLine(level, {-8.5F, 1.4F, 0.0F}, 0.6F, white, {});
    const Entity mixLine = addLine(level, {-8.5F, 0.2F, 0.0F}, 0.6F, white, {});
    addLine(level, {-8.5F, -3.6F, 0.0F}, 0.35F, gray,
            "C crossfade the music, U underwater, Space blip, Esc quit");

    Demo demo;
    demo.music = mixer.crossfadeTo(engine, {}, day, musicParams, 1.0F); // fades in from silence
    const auto showState = [&] {
        level.world().get<Text>(musicLine).text = std::string("Music: ") + (demo.night ? "night" : "day") +
                                                  (demo.crossfadeLeft > 0.0F ? " (crossfading)" : "");
        level.world().get<Text>(mixLine).text = demo.underwater ? "Mix: underwater" : "Mix: normal";
    };
    showState();

    u32 frame = 0;
    const auto update = [&](App& running, f32 deltaSeconds) {
        ++frame;
        const Input& input = running.input();
        if (input.wasPressed(Key::Escape)) {
            running.quit();
        }
        const bool crossfade = input.wasPressed(Key::C) || (autoplay && frame % 120 == 60);
        const bool toggleMix = input.wasPressed(Key::U) || (autoplay && frame % 120 == 0);
        if (input.wasPressed(Key::Space) || (autoplay && frame % 30 == 15)) {
            engine.play(effect, {.volume = 0.8F});
        }
        const bool wasCrossfading = demo.crossfadeLeft > 0.0F;
        demo.crossfadeLeft = std::max(demo.crossfadeLeft - deltaSeconds, 0.0F);
        bool changed = wasCrossfading && demo.crossfadeLeft == 0.0F;
        if (crossfade && demo.crossfadeLeft == 0.0F) {
            const audio::VoiceHandle next = mixer.crossfadeTo(engine, demo.music, demo.night ? day : night,
                                                              musicParams, kCrossfadeSeconds);
            if (!next.isNull()) {
                demo.music = next;
                demo.night = !demo.night;
                demo.crossfadeLeft = kCrossfadeSeconds;
                changed = true;
            }
        }
        if (toggleMix) {
            demo.underwater = !demo.underwater;
            mixer.transitionTo(demo.underwater ? "underwater" : "normal", kSnapshotSeconds);
            changed = true;
        }
        mixer.update(engine, deltaSeconds);
        if (changed) {
            showState();
        }
    };
    const int exitCode = app.run(level, {.update = update});
    log::flush();
    return exitCode;
}
