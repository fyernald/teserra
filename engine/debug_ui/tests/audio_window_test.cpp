// The Audio window (#775): the voices of an engine counted per bus, and the window drawing the engine's
// output, buses and voices on an offline engine.

#include <teserra/debug_ui/audio_window.hpp>

#include <teserra/audio/audio_clip.hpp>
#include <teserra/audio/audio_engine.hpp>
#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;

namespace {

audio::AudioClip clipOf(usize frames) {
    const std::vector<f32> samples(frames, 0.25F);
    return *audio::AudioClip::create(48'000, 1, samples);
}

} // namespace

TEST_CASE("voicesOnBus: counts the voices of one bus", "[debug_ui][audio]") {
    std::vector<audio::VoiceInfo> voices(3);
    voices[0].bus = audio::Bus::Music;
    voices[1].bus = audio::Bus::Effects;
    voices[2].bus = audio::Bus::Effects;
    CHECK(voicesOnBus(voices, audio::Bus::Music) == 1);
    CHECK(voicesOnBus(voices, audio::Bus::Effects) == 2);
    CHECK(voicesOnBus(voices, audio::Bus::Master) == 0);
    CHECK(voicesOnBus({}, audio::Bus::Music) == 0);
}

TEST_CASE("AudioWindow: draws the buses and the voices of an engine, with and without voices",
          "[debug_ui][audio]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    auto created = audio::AudioEngine::create({.output = audio::Output::Offline});
    REQUIRE(created.has_value());
    audio::AudioEngine& engine = **created;
    AudioWindow window;
    const auto drawFrames = [&] {
        for (int frame = 0; frame < 2; ++frame) { // ImGui draws a window's content from its second frame on
            debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
            ImGui::Begin("Audio");
            window.draw(engine);
            ImGui::End();
            debugUi->endFrame();
        }
    };
    drawFrames();
    const int withoutVoices = debugUi->drawData()->TotalVtxCount;
    CHECK(withoutVoices > 0);

    const audio::AudioClip clip = clipOf(48'000);
    engine.play(clip, {.loop = true, .bus = audio::Bus::Music});
    engine.play(clip, {.spatial = true});
    engine.setBusMuted(audio::Bus::Effects, true);
    drawFrames();
    CHECK(debugUi->drawData()->TotalVtxCount > 0); // the table of voices
    CHECK(engine.voices().size() == 2);
    CHECK(engine.isBusMuted(audio::Bus::Effects)); // drawing changes nothing
}

TEST_CASE("AudioWindow: the open effects sections draw more, and drawing them changes no effect",
          "[debug_ui][audio]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    auto created = audio::AudioEngine::create({.output = audio::Output::Offline});
    REQUIRE(created.has_value());
    audio::AudioEngine& engine = **created;
    engine.setBusLowPass(audio::Bus::Music, 800.0F);
    engine.setBusEcho(audio::Bus::Music, 0.2F, 0.4F, 0.6F);
    engine.setBusReverb(audio::Bus::Effects, 0.7F, 0.2F, 0.3F);
    engine.setBusCompressor(audio::Bus::Effects, {.thresholdDb = -12.0F, .ratio = 3.0F});
    const auto drawn = [&](bool open) {
        AudioWindow window;
        window.setEffectsOpen(open);
        for (int frame = 0; frame < 2; ++frame) {
            debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
            ImGui::Begin(open ? "Audio, effects open" : "Audio, effects closed"); // each keeps its own state
            window.draw(engine);
            ImGui::End();
            debugUi->endFrame();
        }
        return debugUi->drawData()->TotalVtxCount;
    };
    const int closed = drawn(false);
    const int open = drawn(true);
    CHECK(open > closed);
    // Only a change by hand reaches the engine: the settings are as they were.
    CHECK(engine.busLowPass(audio::Bus::Music) == 800.0F);
    CHECK(engine.busEchoDelay(audio::Bus::Music) == 0.2F);
    CHECK(engine.busEchoDecay(audio::Bus::Music) == 0.4F);
    CHECK(engine.busEchoWet(audio::Bus::Music) == 0.6F);
    CHECK(engine.busReverbRoomSize(audio::Bus::Effects) == 0.7F);
    CHECK(engine.busReverbWet(audio::Bus::Effects) == 0.3F);
    CHECK(engine.busCompressor(audio::Bus::Effects).ratio == 3.0F);
    CHECK(engine.busHighPass(audio::Bus::Music) == 0.0F);
}
