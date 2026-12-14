// SoundContainer and Playlist (part of #593): the picks of each order, checked on indices, and a playlist
// that moves from track to track on the offline output, checked on the samples that come out.

#include <teserra/audio/sound_container.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::audio;
using Catch::Approx;

namespace {

constexpr u32 kRate = 48'000;
constexpr usize kTrackFrames = 4'800; // 100 ms
constexpr usize kBlock = 480;

std::unique_ptr<AudioEngine> offlineEngine() {
    auto engine = AudioEngine::create({.output = Output::Offline, .maxVoices = 8});
    REQUIRE(engine.has_value());
    return std::move(*engine);
}

// A mono clip of 100 ms of `value`, so that the level that comes out tells which clip plays.
AudioClip constantClip(f32 value) {
    const std::vector<f32> samples(kTrackFrames, value);
    return *AudioClip::create(kRate, 1, samples);
}

// Clip i plays at a level of (i + 1) / 10.
std::vector<AudioClip> numberedClips(usize count) {
    std::vector<AudioClip> clips;
    clips.reserve(count);
    for (usize i = 0; i < count; ++i) {
        clips.push_back(constantClip(static_cast<f32>(i + 1) / 10.0F));
    }
    return clips;
}

// The level of the left channel in the middle of the next block.
f32 renderBlock(AudioEngine& engine) {
    std::vector<f32> mix(kBlock * 2);
    engine.render(mix);
    return mix[kBlock];
}

// Renders past the end of the track playing, then reclaims its voice as the App's frame would.
void playToEnd(AudioEngine& engine) {
    std::vector<f32> mix((kTrackFrames + kBlock) * 2);
    engine.render(mix);
    engine.update();
}

std::vector<usize> picks(SoundContainer& container, usize count) {
    std::vector<usize> result;
    result.reserve(count);
    for (usize i = 0; i < count; ++i) {
        result.push_back(container.next());
    }
    return result;
}

} // namespace

TEST_CASE("SoundContainer: Random never plays the same clip twice in a row, and reaches every clip",
          "[audio][container]") {
    SoundContainer container(numberedClips(4), {.order = PickOrder::Random, .seed = 3});
    const std::vector<usize> order = picks(container, 400);
    std::vector<usize> counts(4);
    for (usize i = 0; i < order.size(); ++i) {
        REQUIRE(order[i] < 4);
        ++counts[order[i]];
        if (i > 0) {
            CHECK(order[i] != order[i - 1]);
        }
    }
    // Evenly enough: about 100 each.
    CHECK(std::ranges::all_of(counts, [](usize count) { return count > 60 && count < 140; }));

    // The same seed picks the same clips, and reset() starts the picks over.
    SoundContainer again(numberedClips(4), {.order = PickOrder::Random, .seed = 3});
    CHECK(picks(again, 400) == order);
    again.reset();
    CHECK(picks(again, 400) == order);
    SoundContainer other(numberedClips(4), {.order = PickOrder::Random, .seed = 4});
    CHECK(picks(other, 400) != order);
}

TEST_CASE("SoundContainer: Shuffle plays every clip once a round, and a round never starts with the last one",
          "[audio][container]") {
    SoundContainer container(numberedClips(5), {.order = PickOrder::Shuffle, .seed = 11});
    std::vector<usize> previous;
    for (int round = 0; round < 50; ++round) {
        std::vector<usize> order = picks(container, 5);
        if (!previous.empty()) {
            CHECK(order.front() != previous.back());
        }
        previous = order;
        std::ranges::sort(order);
        CHECK(order == std::vector<usize>{0, 1, 2, 3, 4});
    }

    // startRound() shuffles a new round at once, and add() starts one that includes the new clip.
    (void)container.next();
    container.add(constantClip(0.9F));
    std::vector<usize> order = picks(container, 6);
    std::ranges::sort(order);
    CHECK(order == std::vector<usize>{0, 1, 2, 3, 4, 5});
}

TEST_CASE("SoundContainer: Sequence plays the clips in order and wraps", "[audio][container]") {
    SoundContainer container(numberedClips(3), {.order = PickOrder::Sequence});
    CHECK(container.order() == PickOrder::Sequence);
    CHECK(picks(container, 7) == std::vector<usize>{0, 1, 2, 0, 1, 2, 0});
    container.startRound();
    CHECK(container.next() == 0);
}

TEST_CASE("SoundContainer: one clip always plays, and an empty container plays nothing",
          "[audio][container]") {
    SoundContainer single(numberedClips(1), {.order = PickOrder::Random});
    CHECK(picks(single, 3) == std::vector<usize>{0, 0, 0});
    SoundContainer shuffled(numberedClips(1), {.order = PickOrder::Shuffle});
    CHECK(picks(shuffled, 3) == std::vector<usize>{0, 0, 0});

    const auto engine = offlineEngine();
    SoundContainer empty;
    CHECK(empty.empty());
    CHECK(empty.play(*engine).isNull());
    CHECK(engine->voiceCount() == 0);
}

TEST_CASE("SoundContainer: play() plays the clip it picks with the params", "[audio][container]") {
    const auto engine = offlineEngine();
    SoundContainer container(numberedClips(3), {.order = PickOrder::Sequence});
    const VoiceHandle first = container.play(*engine, {.volume = 0.5F});
    REQUIRE_FALSE(first.isNull());
    CHECK(renderBlock(*engine) == Approx(0.05F)); // clip 0 (0.1) at half volume
    engine->stop(first);
    container.play(*engine);
    CHECK(renderBlock(*engine) == Approx(0.2F)); // clip 1
    CHECK(container.size() == 3);
    CHECK(container.clip(2).frameCount() == kTrackFrames);
}

TEST_CASE("Playlist: the next track starts when one ends, on the Music bus", "[audio][playlist]") {
    const auto engine = offlineEngine();
    Playlist playlist(numberedClips(3));
    CHECK_FALSE(playlist.active());
    playlist.start(*engine);
    CHECK(playlist.active());
    CHECK(playlist.track() == 0);
    CHECK(renderBlock(*engine) == Approx(0.1F));

    engine->setBusVolume(Bus::Music, 0.5F);
    CHECK(renderBlock(*engine) == Approx(0.05F)); // on the Music bus
    engine->setBusVolume(Bus::Music, 1.0F);

    playToEnd(*engine);
    playlist.update(*engine);
    CHECK(playlist.track() == 1);
    CHECK(renderBlock(*engine) == Approx(0.2F));

    // An update while a track plays changes nothing.
    const VoiceHandle voice = playlist.voice();
    playlist.update(*engine);
    CHECK(playlist.voice() == voice);

    playToEnd(*engine);
    playlist.update(*engine);
    playToEnd(*engine);
    playlist.update(*engine);
    CHECK(playlist.track() == 0); // it repeats by default
    CHECK(renderBlock(*engine) == Approx(0.1F));
}

TEST_CASE("Playlist: without repeat it ends after one round, and a looping track is not looped",
          "[audio][playlist]") {
    const auto engine = offlineEngine();
    Playlist playlist(numberedClips(2),
                      {.order = PickOrder::Shuffle, .repeat = false, .seed = 5, .params = {.loop = true}});
    playlist.start(*engine);
    std::vector<usize> played{playlist.track()};
    playToEnd(*engine);
    playlist.update(*engine);
    played.push_back(playlist.track());
    std::ranges::sort(played);
    CHECK(played == std::vector<usize>{0, 1});

    playToEnd(*engine);
    playlist.update(*engine);
    CHECK_FALSE(playlist.active());
    CHECK(playlist.voice().isNull());
    CHECK(renderBlock(*engine) == 0.0F);

    // start() plays a new round.
    playlist.start(*engine);
    CHECK(playlist.active());
    CHECK(renderBlock(*engine) > 0.0F);
}

TEST_CASE("Playlist: skip() moves on at once or keeps the old track for a crossfade, and stop() ends it",
          "[audio][playlist]") {
    const auto engine = offlineEngine();
    Playlist playlist(numberedClips(3));
    playlist.start(*engine);
    const VoiceHandle first = playlist.voice();
    playlist.skip(*engine);
    CHECK_FALSE(engine->isPlaying(first));
    CHECK(playlist.track() == 1);
    CHECK(renderBlock(*engine) == Approx(0.2F));

    const VoiceHandle second = playlist.voice();
    playlist.skip(*engine, false);
    CHECK(engine->isPlaying(second));
    CHECK(playlist.track() == 2);
    CHECK(renderBlock(*engine) == Approx(0.5F)); // 0.2 and 0.3 together

    playlist.stop(*engine);
    CHECK_FALSE(playlist.active());
    playlist.update(*engine);
    CHECK(playlist.voice().isNull());
    engine->stopAll();
    CHECK(renderBlock(*engine) == 0.0F);

    Playlist empty;
    empty.start(*engine);
    CHECK_FALSE(empty.active());
    CHECK(empty.size() == 0);
}
