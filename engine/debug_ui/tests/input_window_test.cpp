// The input window (#621): the rows of a game's actions with their sources as prompts read them, the rebound
// ones marked, the live values, and the window drawing.

#include <teserra/debug_ui/input_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/input_actions.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;
using namespace teserra::platform;
using Catch::Approx;

namespace {

struct Game {
    Game() {
        jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
        steer = actions.addAxis("steer", {AxisSource{Key::A, Key::D}});
        move = actions.addAxis2D("move", {Axis2DKeys{Key::W, Key::S, Key::A, Key::D}, GamepadStick::Left});
        idle = actions.addButton("idle", {});
    }

    InputActions actions;
    ActionId jump;
    ActionId steer;
    ActionId move;
    ActionId idle;
};

void frame(Input& input, InputActions& actions, std::initializer_list<Event> events = {}) {
    input.beginFrame();
    for (const Event& event : events) {
        input.processEvent(event);
    }
    actions.update(input);
}

} // namespace

TEST_CASE("listActions: one row per action with its kind and its sources", "[debug_ui][input]") {
    Game game;
    std::vector<ActionRow> rows;
    listActions(game.actions, rows);
    REQUIRE(rows.size() == 4);

    CHECK(rows[0].name == "jump");
    CHECK(rows[0].kind == "button");
    CHECK(rows[0].sources ==
          describe(ActionSource{Key::Space}) + ", " + describe(ActionSource{GamepadButton::South}));
    CHECK(rows[1].kind == "axis");
    CHECK(rows[1].sources == describe(ActionSource{Key::A}) + " / " + describe(ActionSource{Key::D}));
    CHECK(rows[2].kind == "2D axis");
    CHECK(rows[2].sources.ends_with(", left stick"));
    CHECK(rows[3].sources == "none");
    for (const ActionRow& row : rows) {
        CHECK_FALSE(row.rebound);
        CHECK_FALSE(row.down);
        CHECK(row.value == 0.0F);
    }
}

TEST_CASE("listActions: a rebound action is marked", "[debug_ui][input]") {
    Game game;
    game.actions.clear(game.jump);
    game.actions.bind(game.jump, Key::Enter);
    std::vector<ActionRow> rows;
    listActions(game.actions, rows);
    CHECK(rows[0].rebound);
    CHECK(rows[0].sources == describe(ActionSource{Key::Enter}));
    CHECK_FALSE(rows[1].rebound);
}

TEST_CASE("listActions: the rows show the live values", "[debug_ui][input]") {
    Game game;
    Input input;
    std::vector<ActionRow> rows;
    frame(input, game.actions,
          {KeyChanged{.key = Key::Space, .down = true, .repeat = false},
           KeyChanged{.key = Key::D, .down = true, .repeat = false}});
    listActions(game.actions, rows);
    CHECK(rows[0].down);
    CHECK(rows[0].value == Approx(1.0F));
    CHECK(rows[1].value == Approx(1.0F));
    CHECK_FALSE(rows[3].down);

    // The rows are refilled, not appended to.
    frame(input, game.actions, {KeyChanged{.key = Key::Space, .down = false, .repeat = false}});
    listActions(game.actions, rows);
    REQUIRE(rows.size() == 4);
    CHECK_FALSE(rows[0].down);
}

TEST_CASE("describeSources: an action with several kinds of source reads them in turn", "[debug_ui][input]") {
    ActionDefinition definition;
    definition.name = "mixed";
    definition.kind = ActionKind::Button;
    CHECK(describeSources(definition) == "none");
    definition.buttons = {Key::E};
    definition.axes = {AxisSource{Key::Q, Key::R}};
    definition.directions = {GamepadStick::Right};
    CHECK(describeSources(definition) == describe(ActionSource{Key::E}) + ", " +
                                             describe(ActionSource{Key::Q}) + " / " +
                                             describe(ActionSource{Key::R}) + ", right stick");
}

TEST_CASE("InputWindow: draws the actions of a game, and a game without any", "[debug_ui][input]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    Game game;
    InputActions none;
    InputWindow window;
    bool useGame = true;
    debugUi->addWindow("Input", [&] { window.draw(useGame ? game.actions : none); });
    for (int frameIndex = 0; frameIndex < 3; ++frameIndex) {
        useGame = frameIndex < 2;
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
}
