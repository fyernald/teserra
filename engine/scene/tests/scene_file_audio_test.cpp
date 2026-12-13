// Scene files with audio (#668): an AudioSource saves its clip by path and its bus by name, and an
// AudioListener is a tag. Needs the audio module.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/audio/audio_clip.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/audio_components.hpp>
#include <teserra/scene/scene_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

SceneWriteOptions countingIds(const assets::AssetRegistry* registry) {
    return {.newId = [next = u64{1}]() mutable { return next++; }, .assets = registry};
}

} // namespace

TEST_CASE("The built-in schema has the audio components when there is audio", "[scene][scene_file][audio]") {
    const SceneSchema schema = SceneSchema::builtIn();
    CHECK(schema.find("AudioSource") != nullptr);
    CHECK(schema.find("AudioListener") != nullptr);
    CHECK(schema.find("AudioSourceVoices") == nullptr); // the voices that play: running state
}

TEST_CASE("An audio source round trips with its clip by path, its bus by name and its distances",
          "[scene][scene_file][audio]") {
    assets::AssetRegistry registry;
    const assets::Asset<audio::AudioClip> clip = registry.load<audio::AudioClip>("game://step.clip", [] {
        const std::vector<f32> samples(480, 0.25F);
        return audio::AudioClip::create(48'000, 1, samples);
    });
    ecs::World world;
    const ecs::Entity source = world.create();
    world.add<AudioSource>(source, AudioSource{.clip = clip,
                                               .bus = audio::Bus::Music,
                                               .volume = 0.5F,
                                               .pitch = 1.25F,
                                               .loop = true,
                                               .playing = false,
                                               .spatial = true,
                                               .minDistance = 2.0F,
                                               .maxDistance = 30.0F});
    world.add<AudioListener>(world.create());
    const Result<std::string> saved = writeScene(world, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(saved.has_value());
    CHECK(saved->find("\"clip\": \"game://step.clip\"") != std::string::npos);
    CHECK(saved->find("\"bus\": \"Music\"") != std::string::npos);
    CHECK(saved->find("\"AudioListener\": {}") != std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, SceneSchema::builtIn(), *saved, {.assets = &registry});
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    bool found = false;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const AudioSource* back = loaded.tryGet<AudioSource>(entity)) {
            found = true;
            CHECK(back->clip.id() == clip.id());
            CHECK(back->bus == audio::Bus::Music);
            CHECK(back->volume == 0.5F);
            CHECK(back->pitch == 1.25F);
            CHECK(back->loop);
            CHECK_FALSE(back->playing);
            CHECK(back->spatial);
            CHECK(back->minDistance == 2.0F);
            CHECK(back->maxDistance == 30.0F);
        }
    });
    CHECK(found);
    const Result<std::string> again = writeScene(loaded, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(again.has_value());
    CHECK(*again == *saved);
}

TEST_CASE("A bad bus name is skipped and counted, and the rest of the source is read",
          "[scene][scene_file][audio]") {
    ecs::World world;
    const Result<SceneLoad> load = readScene(
        world, SceneSchema::builtIn(),
        R"({"version": 1, "entities": [{"id": "1", "components": {"AudioSource": {"bus": "Voice", "volume": 0.3}}}]})");
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 1);
    world.forEachEntity([&](ecs::Entity entity) {
        CHECK(world.get<AudioSource>(entity).volume == 0.3F);
        CHECK(world.get<AudioSource>(entity).bus == audio::Bus::Effects);
    });
}
