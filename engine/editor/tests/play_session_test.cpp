// Playing in the editor (#1024): a copy of the document's scene runs with the systems of the game, pauses and
// goes one frame at a time, and after a stop the document is what it was.

#include <teserra/editor/play_session.hpp>

#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/transform.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <format>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::undo;

namespace teserra::editor::test {

// A component of the game: how fast its entity moves to the right.
struct Walk {
    f32 speed = 0.0F;
};

// What the game's systems share: how often they ran, and something that shows when the scene is destroyed.
struct GameState {
    int frames = 0;
    int starts = 0;
    std::shared_ptr<int> alive{};
};

} // namespace teserra::editor::test

TESERRA_COMPONENT(teserra::editor::test::Walk, "Walk");
TESERRA_FIELDS(teserra::editor::test::Walk, speed);

namespace {

using teserra::editor::test::GameState;
using teserra::editor::test::Walk;

constexpr f32 kFrame = 0.5F;

// The room, whose crate walks to the right when the game runs.
struct Game : RoomDocument {
    Game() {
        schema.add<Walk>();
        const std::array touched{at(0x14)};
        REQUIRE(document
                    .change("Walk", touched,
                            [&](ecs::World& world) -> Result<void> {
                                world.add<Walk>(touched[0], Walk{.speed = 2.0F});
                                return {};
                            })
                    .has_value());
    }

    // The function a game adds its systems with.
    void setup(scene::Scene& scene) {
        ++setups;
        scene.world().insertResource<GameState>(GameState{.alive = alive});
        scene.systems()
            .add(ecs::Phase::Startup, "game.start",
                 [](ecs::SystemContext& context) { ++context.resource<GameState>().starts; })
            .writesResource<GameState>();
        scene.systems()
            .add(ecs::Phase::Update, "game.walk",
                 [](ecs::SystemContext& context) {
                     ++context.resource<GameState>().frames;
                     const f32 seconds = context.resource<const scene::Time>().deltaSeconds();
                     for (auto [entity, walk, transform] : context.view<const Walk, scene::Transform>()) {
                         transform.position.x += walk.speed * seconds;
                     }
                 })
            .reads<Walk>()
            .writes<scene::Transform>()
            .readsResource<scene::Time>()
            .writesResource<GameState>();
    }

    // A frame of an App that shows the session's scene, ending with the tool's update().
    void frame() {
        scene::Scene& scene = session.shown().scene();
        const bool running = session.running();
        if (running) {
            scene.run(ecs::Phase::Startup);
        }
        scene.time().advance(running ? kFrame : 0.0F, kFrame);
        scene.run(ecs::Phase::PreUpdate);
        if (running) {
            scene.run(ecs::Phase::FixedUpdate);
            scene.run(ecs::Phase::Update);
        }
        session.update();
        scene.run(ecs::Phase::PostUpdate); // still the scene the frame began with, as in the App
        scene.run(ecs::Phase::Last);
    }

    // Where the crate is in the scene that is shown.
    [[nodiscard]] f32 crate() {
        Document& shown = session.shown();
        return shown.world().get<scene::Transform>(shown.entity(0x14)).position.x;
    }

    [[nodiscard]] const GameState& state() { return session.shown().world().resource<GameState>(); }

    int setups = 0;
    std::shared_ptr<int> alive = std::make_shared<int>(0);
    PlaySession session{document, [this](scene::Scene& scene) { setup(scene); }};
};

} // namespace

TEST_CASE("PlaySession: the game plays in a copy, and a stop leaves the document as it was",
          "[editor][play]") {
    Game game;
    const std::array crate{game.at(0x14)};
    game.document.select(crate);
    const std::string before = game.file();
    CHECK(game.session.state() == PlayState::Stopped);
    CHECK_FALSE(game.session.running());
    CHECK(&game.session.shown() == &game.document);

    REQUIRE(game.session.play().has_value());
    CHECK(game.session.state() == PlayState::Playing);
    CHECK(game.session.running());
    CHECK(&game.session.shown() != &game.document);
    CHECK(game.session.shown().path().empty()); // not to be saved over the file
    CHECK(game.session.shown().isSelected(0x14));
    game.frame();
    game.frame();
    CHECK(game.crate() == 6.0F); // the edit of the document plays though it was never saved
    CHECK(game.state().starts == 1);
    CHECK(game.state().frames == 2);
    CHECK(game.document.world().get<scene::Transform>(crate[0]).position.x == 4.0F);

    game.session.stop();
    CHECK(game.session.state() == PlayState::Stopped);
    CHECK_FALSE(game.session.running());
    CHECK(&game.session.shown() == &game.document);
    CHECK(game.file() == before);
    CHECK(game.document.path() == "assets://levels/room.tscene");
    CHECK(game.document.isSelected(0x14));
    CHECK(game.document.modified());
    CHECK(game.document.undoLabel() == "Walk");
    REQUIRE(undo(game.document));
    CHECK_FALSE(game.document.modified());
}

TEST_CASE("PlaySession: a paused game stands still and steps one frame at a time", "[editor][play]") {
    Game game;
    REQUIRE(game.session.play().has_value());
    game.frame();
    CHECK(game.crate() == 5.0F);

    game.session.pause();
    CHECK(game.session.state() == PlayState::Paused);
    game.frame();
    game.frame();
    CHECK(game.crate() == 5.0F);

    CHECK_FALSE(game.session.stepping());
    game.session.step();
    CHECK(game.session.state() == PlayState::Paused);
    CHECK(game.session.running());
    CHECK(game.session.stepping());
    game.session.update(); // of the frame the button was pressed in: the step has not run yet
    CHECK(game.session.running());
    game.frame();
    CHECK_FALSE(game.session.running());
    CHECK_FALSE(game.session.stepping());
    game.frame();
    CHECK(game.crate() == 6.0F);

    REQUIRE(game.session.play().has_value()); // goes on, with the same copy
    game.frame();
    CHECK(game.crate() == 7.0F);
    CHECK(game.setups == 1);

    game.session.step(); // while it plays: one more frame, then paused
    game.frame();
    game.frame();
    CHECK(game.crate() == 8.0F);
    CHECK(game.session.state() == PlayState::Paused);
}

TEST_CASE("PlaySession: edits made while the game plays are lost with the copy", "[editor][play]") {
    Game game;
    const std::string before = game.file();
    REQUIRE(game.session.play().has_value());
    Document& played = game.session.shown();
    const std::array crate{played.entity(0x14)};
    REQUIRE(rename(played, crate[0], "Barrel").has_value());
    CHECK(played.undoLabel() != game.document.undoLabel());
    const std::array door{played.entity(0x11)};
    REQUIRE(deleteEntities(played, door).has_value());
    game.frame();
    CHECK(played.world().get<scene::Name>(crate[0]).value == "Barrel");
    CHECK(game.file() == before);

    game.session.stop();
    game.frame();
    CHECK(game.file() == before);
    CHECK(game.document.undoLabel() == "Walk");

    REQUIRE(game.session.play().has_value()); // from the document again
    CHECK(game.crate() == 4.0F);
    CHECK_FALSE(game.session.shown().entity(0x11).isNull());
    game.frame();
    CHECK(game.state().starts == 1);
    CHECK(game.state().frames == 1);
    CHECK(game.setups == 2);
}

TEST_CASE("PlaySession: a stopped copy outlives the frame it was stopped in", "[editor][play]") {
    Game game;
    const auto without = game.alive.use_count();
    REQUIRE(game.session.play().has_value());
    game.frame();
    CHECK(game.alive.use_count() == without + 1);
    scene::Scene& played = game.session.shown().scene();

    // Stopped, played and stopped again in one frame, with update() after them: the App ends its frame with
    // the scene it began with.
    game.session.stop();
    REQUIRE(game.session.play().has_value());
    game.session.stop();
    game.session.update();
    CHECK(game.alive.use_count() == without + 2);
    CHECK(played.world().entityCount() == 0);
    played.run(ecs::Phase::PostUpdate);
    played.run(ecs::Phase::Extract);

    game.frame();
    CHECK(game.alive.use_count() == without);
}

TEST_CASE("PlaySession: pause, step and stop do nothing while nothing plays", "[editor][play]") {
    RoomDocument room;
    PlaySession session(room.document);
    const std::string before = room.file();
    session.pause();
    session.step();
    session.stop();
    session.update();
    CHECK(session.state() == PlayState::Stopped);
    CHECK_FALSE(session.running());
    CHECK(&session.shown() == &room.document);

    // Without systems of a game, the scene plays with the engine's.
    REQUIRE(session.play().has_value());
    session.shown().scene().run(ecs::Phase::PostUpdate);
    session.stop();
    CHECK(room.file() == before);
}

TEST_CASE("PlaySession: the speed of the game scales its time, kept from one play to the next",
          "[editor][play]") {
    Game game;
    CHECK(game.session.speed() == 1.0F);
    game.session.setSpeed(2.0F);
    REQUIRE(game.session.play().has_value());
    game.frame();
    CHECK(game.crate() == 6.0F); // two seconds of the game in half a second
    CHECK(game.session.shown().scene().time().timeScale() == 2.0F);
    CHECK(game.edited.time().timeScale() == 1.0F); // the document's scene keeps real time

    game.session.setSpeed(0.5F); // while it plays, from its next frame
    game.frame();
    CHECK(game.crate() == 6.5F);

    game.session.stop();
    REQUIRE(game.session.play().has_value()); // a new copy, at the same speed
    CHECK(game.session.shown().scene().time().timeScale() == 0.5F);

    game.session.setSpeed(100.0F);
    CHECK(game.session.speed() == PlaySession::kMaxSpeed);
    game.session.setSpeed(0.0F);
    CHECK(game.session.speed() == PlaySession::kMinSpeed);
}

TEST_CASE("fasterSpeed and slowerSpeed: the steps of the toolbar, and how it shows them", "[editor][play]") {
    CHECK(fasterSpeed(1.0F) == 2.0F);
    CHECK(fasterSpeed(0.1F) == 0.25F);
    CHECK(fasterSpeed(3.0F) == 4.0F);
    CHECK(fasterSpeed(4.0F) == 4.0F);
    CHECK(fasterSpeed(1.5F) == 2.0F); // a speed between steps goes to the next one
    CHECK(slowerSpeed(1.0F) == 0.5F);
    CHECK(slowerSpeed(0.25F) == 0.1F);
    CHECK(slowerSpeed(0.1F) == 0.1F);
    CHECK(slowerSpeed(1.5F) == 1.0F);
    CHECK(speedText(1.0F) == "1x");
    CHECK(speedText(0.25F) == "0.25x");
    CHECK(speedText(0.1F) == "0.1x");
    CHECK(speedText(4.0F) == "4x");
}

TEST_CASE("PlaySession: a scene larger than the examples plays its first frame within a second",
          "[editor][play]") {
    // A thousand entities with sprites, children and colliders: the example scenes have far fewer.
    std::string file = R"({"version": 1, "entities": [)";
    for (int index = 0; index < 1000; ++index) {
        file += std::format(
            R"({}{{"id": "{}", "components": {{"Name": {{"value": "Thing {}"}}, "Transform": {{"position": [{}, {}, 0]}},)"
            R"( "SpriteRenderer": {{}}, "Collider": {{"size": [1, 1]}}{}}}}})",
            index == 0 ? "" : ",", index + 1, index, index % 40, index / 40,
            index > 0 ? std::format(R"(, "Parent": {{"entity": "{}"}})", (index / 10) + 1) : std::string());
    }
    file += "]}";
    RoomDocument room;
    REQUIRE(room.document.open(file, "assets://levels/many.tscene").has_value());
    PlaySession session(room.document);

    const auto start = std::chrono::steady_clock::now();
    REQUIRE(session.play().has_value());
    scene::Scene& played = session.shown().scene();
    played.run(ecs::Phase::Startup);
    played.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    played.run(ecs::Phase::PreUpdate);
    played.run(ecs::Phase::FixedUpdate);
    played.run(ecs::Phase::Update);
    played.run(ecs::Phase::PostUpdate);
    played.run(ecs::Phase::Last);
    const auto seconds = std::chrono::duration<f64>(std::chrono::steady_clock::now() - start).count();
    CHECK(session.shown().world().entityCount() >= 1000);
    INFO(seconds);
    CHECK(seconds < 1.0);
}
