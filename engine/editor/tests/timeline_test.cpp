// The timeline (#1034): the tracks of the selected entity's clip, keys added from its values, moved, eased,
// copied and deleted, each a step of the history that undo takes back from the file; the clip scrubbed and
// played on the entity without playing the game, which gets its values back after; a new clip for an entity
// without one, which the game then plays as the editor showed it.

#include <teserra/editor/panels/timeline.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/property_clip_def.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::editor;
using Catch::Approx;
using teserra::editor::test::redo;
using teserra::editor::test::undo;
using teserra::editor::test::WindowFrames;

namespace {

constexpr std::string_view kDoor = R"({"version": 1, "duration": 2, "tracks": [
    {"target": "Transform.position", "keys": [{"t": 0, "v": [0, 0, 0]}, {"t": 2, "v": [4, 0, 0]}]}]})";

// A project with a clip, and a window with the timeline on a document whose door plays it.
struct Timeline {
    Timeline() {
        files.addTextFile("/game/assets/door.tclip", kDoor);
        REQUIRE(mounts.mount("assets", "/game/assets"));
        scene::registerSceneAssetLoaders(registry);
        const Result<void> made = document.change("Make door", {}, [&](ecs::World& world) -> Result<void> {
            door = world.create();
            world.add<scene::Name>(door, scene::Name{.value = "Door"});
            world.add<scene::Transform>(door, scene::Transform{.position = {1.0F, 1.0F, 0.0F}});
            world.add<scene::AnimationPlayer>(
                door,
                scene::AnimationPlayer{.source = registry.load<scene::ClipFile>("assets://door.tclip")});
            gate = world.create();
            world.add<scene::Name>(gate, scene::Name{.value = "Gate"});
            world.add<scene::Transform>(gate, scene::Transform{.position = {5.0F, 0.0F, 0.0F}});
            return {};
        });
        REQUIRE(made.has_value());
        addStandardActions(window, document);
        auto panel = std::make_unique<TimelinePanel>();
        timeline = panel.get();
        window.addPanel(std::move(panel));
        frames.build(window, document);
        document.select(std::span<const ecs::Entity>(&door, 1));
        frames.settle();
    }

    [[nodiscard]] scene::PropertyClipDef onDisk(std::string_view path = "assets://door.tclip") {
        const Result<std::vector<std::byte>> bytes = mounts.readFile(path);
        REQUIRE(bytes.has_value());
        const Result<scene::PropertyClip> clip = scene::parsePropertyClip(
            std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), schema); // NOLINT
        REQUIRE(clip.has_value());
        return scene::PropertyClipDef::of(clip.value_or(scene::PropertyClip{}));
    }
    [[nodiscard]] Vec3 position(ecs::Entity entity) {
        return document.world().get<scene::Transform>(entity).position;
    }

    teserra::test::MemoryFileSystem files{"/game"};
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    scene::Scene edited{"Edited"};
    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema, {.assets = &registry, .files = &mounts}};
    ecs::Entity door{};
    ecs::Entity gate{};
    WindowFrames frames;
    EditorWindow window;
    TimelinePanel* timeline = nullptr;
};

} // namespace

TEST_CASE("TimelinePanel: the selected entity's clip, a row of keys for each field",
          "[editor][timeline][window]") {
    Timeline fixture;
    TimelinePanel& panel = *fixture.timeline;
    WindowFrames& frames = fixture.frames;
    REQUIRE(panel.clip() != nullptr);
    CHECK(panel.clipPath() == "assets://door.tclip");
    REQUIRE(panel.clip()->tracks.size() == 1);
    CHECK(frames.shows(panel.lane(0)));
    CHECK(frames.shows(panel.keyMarker(0, 0)));
    CHECK(frames.shows(panel.keyMarker(0, 1)));
    // The later key is right of the earlier one.
    CHECK(frames.rectOf(panel.keyMarker(0, 1)).position.x > frames.rectOf(panel.keyMarker(0, 0)).position.x);
    CHECK(frames.textOf(panel.statusText()) == "0.00 / 2.00 s");

    // Another entity without a clip: New clip is offered.
    fixture.document.select(std::span<const ecs::Entity>(&fixture.gate, 1));
    frames.settle();
    CHECK(panel.clip() == nullptr);
    CHECK(frames.textOf(panel.statusText()) == "This entity plays no clip: New clip makes one.");
}

TEST_CASE("TimelinePanel: scrubbing shows the clip on the entity, and Stop gives its values back",
          "[editor][timeline][window]") {
    Timeline fixture;
    TimelinePanel& panel = *fixture.timeline;
    WindowFrames& frames = fixture.frames;
    const usize steps = fixture.document.history().size();
    panel.setTime(fixture.document, 1.0F);
    CHECK(fixture.position(fixture.door).x == Approx(2.0F)); // halfway from 0 to 4
    CHECK(fixture.document.history().size() == steps);       // showing is no edit

    frames.click(panel.playButton());
    CHECK(panel.playing());
    panel.advance(fixture.document, 0.5F);
    CHECK(panel.time() == Approx(1.5F));
    CHECK(fixture.position(fixture.door).x == Approx(3.0F));
    panel.advance(fixture.document, 1.0F); // past the end of a clip that plays once
    CHECK_FALSE(panel.playing());
    CHECK(panel.time() == Approx(2.0F));

    frames.click(panel.stopButton());
    CHECK(fixture.position(fixture.door) == Vec3{1.0F, 1.0F, 0.0F});
    CHECK(panel.time() == 0.0F);
}

TEST_CASE("TimelinePanel: keys added, moved, eased, copied and deleted, each one step undone from the file",
          "[editor][timeline]") {
    Timeline fixture;
    TimelinePanel& panel = *fixture.timeline;
    Document& document = fixture.document;
    const usize steps = document.history().size();

    // Key the Inspector's value at 1 s.
    panel.select(0, std::nullopt);
    panel.setTime(document, 1.0F);
    const Result<void> moved = document.change(
        "Move", std::span<const ecs::Entity>(&fixture.door, 1), [&](ecs::World& world) -> Result<void> {
            world.get<scene::Transform>(fixture.door).position = {0, 3, 0};
            return {};
        });
    REQUIRE(moved.has_value());
    panel.keyHere(document);
    CHECK(document.history().size() == steps + 2);
    scene::PropertyClipDef disk = fixture.onDisk();
    REQUIRE(disk.tracks[0].keys.size() == 3);
    CHECK(disk.tracks[0].keys[1].time == Approx(1.0F));
    CHECK(disk.tracks[0].keys[1].value[1] == Approx(3.0F));
    CHECK(panel.selectedKey() == 1U);

    // Moved: one step however many frames the drag lasts.
    panel.moveKeyTo(document, 1.2F, 42);
    panel.moveKeyTo(document, 1.4F, 42);
    document.closeGesture();
    CHECK(document.history().size() == steps + 3);
    CHECK(fixture.onDisk().tracks[0].keys[1].time == Approx(1.4F));

    panel.nextEase(document);
    CHECK(fixture.onDisk().tracks[0].keys[1].ease == Ease::SineIn);

    panel.copyKey();
    panel.setTime(document, 0.5F);
    panel.pasteKey(document);
    disk = fixture.onDisk();
    REQUIRE(disk.tracks[0].keys.size() == 4);
    CHECK(disk.tracks[0].keys[1].time == Approx(0.5F));
    CHECK(disk.tracks[0].keys[1].ease == Ease::SineIn);

    panel.deleteKey(document);
    CHECK(fixture.onDisk().tracks[0].keys.size() == 3);
    const usize done = document.history().size();

    // Undo takes each back from the file, and the panel shows the file.
    CHECK(undo(document));
    CHECK(fixture.onDisk().tracks[0].keys.size() == 4);
    CHECK(undo(document));
    CHECK(undo(document));
    CHECK(fixture.onDisk().tracks[0].keys[1].ease == Ease::Linear);
    CHECK(redo(document));
    CHECK(fixture.onDisk().tracks[0].keys[1].ease == Ease::SineIn);
    fixture.frames.settle();
    REQUIRE(panel.clip() != nullptr);
    CHECK(panel.clip()->tracks[0].keys[1].ease == Ease::SineIn);
    CHECK(document.history().size() == done);
}

TEST_CASE("TimelinePanel: a track for another field, and a clip's last key stays", "[editor][timeline]") {
    Timeline fixture;
    TimelinePanel& panel = *fixture.timeline;
    Document& document = fixture.document;
    panel.addTrack(document, "Transform.scale");
    REQUIRE(fixture.onDisk().tracks.size() == 2);
    CHECK(fixture.onDisk().tracks[1].target == "Transform.scale");
    panel.addTrack(document, "Transform.scale"); // there already
    CHECK(fixture.onDisk().tracks.size() == 2);
    panel.addTrack(document, "Name.value"); // not a field a clip animates
    CHECK(fixture.onDisk().tracks.size() == 2);

    // Its only key deleted takes the track; the clip's last key stays.
    panel.select(1, 0);
    panel.deleteKey(document);
    CHECK(fixture.onDisk().tracks.size() == 1);
    panel.select(0, 0);
    panel.deleteKey(document);
    panel.select(0, 0);
    panel.deleteKey(document);
    CHECK(fixture.onDisk().tracks[0].keys.size() == 1);
}

TEST_CASE("TimelinePanel: a new clip plays in the game as the editor showed it",
          "[editor][timeline][window]") {
    Timeline fixture;
    TimelinePanel& panel = *fixture.timeline;
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.document;
    document.select(std::span<const ecs::Entity>(&fixture.gate, 1));
    frames.settle();
    frames.click(panel.newClipButton());
    REQUIRE(panel.clip() != nullptr);
    CHECK(panel.clipPath() == "assets://Gate.tclip");
    REQUIRE(document.world().has<scene::AnimationPlayer>(fixture.gate));

    // A second key at 1 s, 2 to the right.
    panel.setTime(document, 1.0F);
    const Result<void> moved = document.change(
        "Move", std::span<const ecs::Entity>(&fixture.gate, 1), [&](ecs::World& world) -> Result<void> {
            world.get<scene::Transform>(fixture.gate).position.x = 7.0F;
            return {};
        });
    REQUIRE(moved.has_value());
    panel.select(0, std::nullopt);
    panel.keyHere(document);
    panel.setTime(document, 0.5F);
    const f32 shown = fixture.position(fixture.gate).x;
    CHECK(shown == Approx(6.0F));

    // The game: the scene saved and loaded, its player reading the file at 0.5 s.
    frames.click(panel.stopButton());
    const Result<std::string> saved = document.save();
    REQUIRE(saved.has_value());
    scene::Scene game{"Game"};
    const Result<scene::SceneLoad> loaded =
        scene::readScene(game.world(), fixture.schema, saved.value_or(""), {.assets = &fixture.registry});
    REQUIRE(loaded.has_value());
    ecs::Entity played{};
    game.world().forEachEntity([&](ecs::Entity entity) {
        if (const auto* name = game.world().tryGet<scene::Name>(entity);
            name != nullptr && name->value == "Gate") {
            played = entity;
        }
    });
    REQUIRE_FALSE(played.isNull());
    const scene::AnimationPlayer& player = game.world().get<scene::AnimationPlayer>(played);
    REQUIRE(player.source.isLoaded());
    const Result<scene::PropertyClip> clip =
        scene::parsePropertyClip(player.source.get().json, fixture.schema);
    REQUIRE(clip.has_value());
    clip->apply(game.world(), fixture.schema, played, 0.5F);
    CHECK(game.world().get<scene::Transform>(played).position.x == Approx(shown));
}
