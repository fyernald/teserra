// Saved input bindings (#621): sources as text, the actions as JSON, and a rebind that survives a save and a
// load through the save data API.

#include <teserra/engine/input_bindings.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::engine;
using namespace teserra::platform;

namespace {

// The actions of a small game, with their default sources.
struct Game {
    Game() {
        jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
        steer = actions.addAxis("steer", {AxisSource{Key::A, Key::D}});
        move = actions.addAxis2D("move", {Axis2DKeys{Key::W, Key::S, Key::A, Key::D}, GamepadStick::Left});
    }

    InputActions actions;
    ActionId jump;
    ActionId steer;
    ActionId move;
};

// Reads `json` (an "actions" member) into `game`.
InputBindingsReport readInto(Game& game, std::string_view json) {
    const Result<assets::JsonDocument> document = assets::JsonDocument::parse(json);
    REQUIRE(document.has_value());
    return readInputBindings(game.actions, document->root());
}

} // namespace

TEST_CASE("Input bindings: a source is written and read back as text", "[engine][input_bindings]") {
    const std::vector<ActionSource> sources{Key::Space,
                                            Key::LeftShift,
                                            MouseButton::Right,
                                            GamepadButton::DpadUp,
                                            AxisHalf{GamepadAxis::LeftX, false},
                                            AxisHalf{GamepadAxis::RightTrigger, true}};

    for (const ActionSource& source : sources) {
        const std::string text = sourceToText(source);
        CAPTURE(text);
        REQUIRE(sourceFromText(text).has_value());
        CHECK(sourceFromText(text).value_or(Key::Unknown) == source);
    }
    CHECK(sourceToText(Key::Space) == "Key:Space");
    CHECK(sourceToText(MouseButton::Right) == "Mouse:Right");
    CHECK(sourceToText(GamepadButton::South) == "Gamepad:South");
    CHECK(sourceToText(AxisHalf{GamepadAxis::LeftX, false}) == "Axis:LeftX-");
}

TEST_CASE("Input bindings: text that is not a source reads as nothing", "[engine][input_bindings]") {
    CHECK_FALSE(sourceFromText("").has_value());
    CHECK_FALSE(sourceFromText("Space").has_value());
    CHECK_FALSE(sourceFromText("Key:").has_value());
    CHECK_FALSE(sourceFromText("Key:Unknown").has_value());
    CHECK_FALSE(sourceFromText("Key:NotAKey").has_value());
    CHECK_FALSE(sourceFromText("Mouse:Thumb").has_value());
    CHECK_FALSE(sourceFromText("Gamepad:Triangle").has_value());
    CHECK_FALSE(sourceFromText("Axis:LeftX").has_value()); // no direction
    CHECK_FALSE(sourceFromText("Axis:Nothing+").has_value());
    CHECK_FALSE(sourceFromText("Pen:Tip").has_value());
}

TEST_CASE("Input bindings: the bindings written read back into a fresh set", "[engine][input_bindings]") {
    Game original;
    original.actions.clear(original.jump);
    original.actions.bind(original.jump, ActionSource{Key::Enter});
    original.actions.bind(original.jump, ActionSource{MouseButton::Left});
    original.actions.bind(original.move, Axis2DSource{GamepadStick::Right});
    assets::JsonWriter json;
    writeInputBindings(original.actions, json);
    REQUIRE(json.isComplete());

    Game fresh;
    const InputBindingsReport report = readInto(fresh, json.text());

    CHECK(report.applied == 3);
    CHECK(report.skipped == 0);
    CHECK(fresh.actions.definition(fresh.jump).buttons == original.actions.definition(original.jump).buttons);
    CHECK(fresh.actions.definition(fresh.steer).axes == original.actions.definition(original.steer).axes);
    CHECK(fresh.actions.definition(fresh.move).directions ==
          original.actions.definition(original.move).directions);
    CHECK(fresh.actions.definition(fresh.jump).buttons.size() == 2);
}

TEST_CASE("Input bindings: an action the file does not name keeps its defaults", "[engine][input_bindings]") {
    Game game;

    const InputBindingsReport report = readInto(game, R"({"jump": {"buttons": ["Key:Enter"]}})");

    CHECK(report.applied == 1);
    CHECK(game.actions.definition(game.jump).buttons == std::vector<ActionSource>{Key::Enter});
    CHECK(game.actions.definition(game.steer).axes.size() == 1); // untouched
    CHECK(game.actions.definition(game.move).directions.size() == 2);
}

TEST_CASE("Input bindings: an entry that does not read is skipped whole and counted",
          "[engine][input_bindings]") {
    const test::LogCapture logs;
    Game game;

    const InputBindingsReport report = readInto(game, R"({
        "jump": {"buttons": ["Key:Enter", "Key:NotAKey"]},
        "gone": {"buttons": ["Key:Q"]},
        "steer": {"buttons": ["Key:Q"]},
        "move": {"directions": [{"stick": "Middle"}]}
    })");

    CHECK(report.applied == 0);
    CHECK(report.skipped == 4);
    // Nothing was half applied.
    CHECK(game.actions.definition(game.jump).buttons ==
          std::vector<ActionSource>{Key::Space, GamepadButton::South});
    CHECK(game.actions.definition(game.steer).axes.size() == 1);
    CHECK(game.actions.definition(game.move).directions.size() == 2);
}

TEST_CASE("Input bindings: they survive a save and a load", "[engine][input_bindings]") {
    test::MemoryFileSystem files;
    files.addDirectory("/user/game");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/game"));
    const assets::SaveData file{mounts, "user://input.json"};
    Game player;
    player.actions.clear(player.jump);
    player.actions.bind(player.jump, ActionSource{Key::J});

    REQUIRE(saveInputBindings(player.actions, file).has_value());
    Game later;
    const InputBindingsReport report = loadInputBindings(later.actions, file);

    CHECK(report.applied == 3);
    CHECK(later.actions.definition(later.jump).buttons == std::vector<ActionSource>{Key::J});
}

TEST_CASE("Input bindings: a missing file, a corrupt one and another version leave the defaults",
          "[engine][input_bindings]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addDirectory("/user/game");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/game"));
    const assets::SaveData file{mounts, "user://input.json"};
    Game game;

    CHECK(loadInputBindings(game.actions, file).applied == 0); // missing

    REQUIRE(mounts.writeFile("user://input.json", std::as_bytes(std::span(std::string_view("{not json")))));
    CHECK(loadInputBindings(game.actions, file).applied == 0); // corrupt

    REQUIRE(saveInputBindings(game.actions, file).has_value());
    const assets::SaveData future{mounts, "user://input.json"};
    REQUIRE(future
                .save(kInputBindingsVersion + 1,
                      [](assets::JsonWriter& json) {
                          json.key("actions")
                              .beginObject()
                              .key("jump")
                              .beginObject()
                              .key("buttons")
                              .beginArray()
                              .string("Key:Q")
                              .endArray()
                              .endObject()
                              .endObject();
                      })
                .has_value());
    CHECK(loadInputBindings(game.actions, future).applied == 0); // another version
    CHECK(game.actions.definition(game.jump).buttons ==
          std::vector<ActionSource>{Key::Space, GamepadButton::South});
}

TEST_CASE("Input bindings: a toggle and a hold time are saved, and a plain action writes neither",
          "[engine][input_bindings]") {
    test::MemoryFileSystem files;
    files.addDirectory("/user/game");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/game"));
    const assets::SaveData file{mounts, "user://input.json"};
    Game player;
    player.actions.setBehavior(player.jump, {.toggle = true, .holdSeconds = 0.4F});
    REQUIRE(saveInputBindings(player.actions, file).has_value());

    Game later;
    const InputBindingsReport report = loadInputBindings(later.actions, file);
    CHECK(report.applied == 3);
    CHECK(report.skipped == 0);
    CHECK(later.actions.behavior(later.jump) == ButtonBehavior{.toggle = true, .holdSeconds = 0.4F});

    // An action the player left alone has no behavior keys, and keeps what the game gave it.
    Game plain;
    plain.actions.setBehavior(plain.jump, {.toggle = true});
    const assets::SaveData other{mounts, "user://plain.json"};
    Game untouched;
    REQUIRE(saveInputBindings(untouched.actions, other).has_value());
    const InputBindingsReport again = loadInputBindings(plain.actions, other);
    CHECK(again.applied == 3);
    CHECK(plain.actions.behavior(plain.jump) == ButtonBehavior{.toggle = true});
}

TEST_CASE("Input bindings: a behavior that is not a boolean and a number is skipped whole",
          "[engine][input_bindings]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addDirectory("/user/game");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/game"));
    files.addTextFile("/user/game/input.json",
                      R"({"version": 1, "actions": {"jump": {"buttons": ["Key:J"], "toggle": "yes"}}})");
    Game player;
    const InputBindingsReport report =
        loadInputBindings(player.actions, assets::SaveData{mounts, "user://input.json"});
    CHECK(report.skipped == 1);
    CHECK(player.actions.definition(player.jump).buttons ==
          std::vector<ActionSource>{Key::Space, GamepadButton::South}); // the defaults stay
    CHECK(player.actions.behavior(player.jump) == ButtonBehavior{});
}
