// Binding presets (#610): a preset moves the sources of every action from their defaults, the one-handed
// layouts mirror the keyboard, and conflicts name the actions that share a source.

#include <teserra/platform/input_presets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace teserra;
using namespace teserra::platform;

namespace {

// A small game's actions, with the sources they are defined with: movement on both WASD and the arrows, an
// attack on J and the mouse, an interact key, a menu on Escape and a zoom axis.
struct Game {
    Game() {
        move = actions.addAxis2D("move",
                                 {Axis2DKeys{Key::A, Key::D, Key::S, Key::W},
                                  Axis2DKeys{Key::Left, Key::Right, Key::Down, Key::Up}, GamepadStick::Left});
        attack = actions.addButton("attack", {Key::J, MouseButton::Left, GamepadButton::West});
        interact = actions.addButton("interact", {Key::E});
        menu = actions.addButton("menu", {Key::Escape});
        zoom = actions.addAxis("zoom", {AxisSource{.negative = Key::Minus, .positive = Key::Equal}});
    }

    InputActions actions;
    ActionId move;
    ActionId attack;
    ActionId interact;
    ActionId menu;
    ActionId zoom;
};

} // namespace

TEST_CASE("Binding presets: a remap moves a source and leaves the rest", "[platform][input][presets]") {
    const std::vector<SourceRemap> swap{{.from = Key::Q, .to = Key::E}, {.from = Key::E, .to = Key::Q}};
    CHECK(remapped(Key::Q, swap) == ActionSource{Key::E});
    CHECK(remapped(Key::E, swap) == ActionSource{Key::Q}); // looked up once: a swap, not a chain
    CHECK(remapped(Key::W, swap) == ActionSource{Key::W});
    CHECK(remapped(MouseButton::Left, swap) == ActionSource{MouseButton::Left});
}

TEST_CASE("Binding presets: the left hand gets the right half's keys and the arrows",
          "[platform][input][presets]") {
    Game game;
    applyBindingPreset(game.actions, leftHandPreset());
    CHECK(leftHandPreset().name == "One hand (left)");

    // The arrows become WASD, which the action has already: bound once.
    const ActionDefinition& move = game.actions.definition(game.move);
    CHECK(move.directions ==
          std::vector<Axis2DSource>{Axis2DKeys{Key::A, Key::D, Key::S, Key::W}, GamepadStick::Left});
    CHECK(game.actions.definition(game.attack).buttons ==
          std::vector<ActionSource>{Key::F, MouseButton::Left, GamepadButton::West});
    CHECK(game.actions.definition(game.interact).buttons == std::vector<ActionSource>{Key::E});
    CHECK(game.actions.definition(game.menu).buttons == std::vector<ActionSource>{Key::Escape});
    // Minus and Equal have no key in their place on the left half.
    CHECK(game.actions.isDefault(game.zoom));
    CHECK(bindingConflicts(game.actions).empty());
}

TEST_CASE("Binding presets: the right hand gets the left half's keys", "[platform][input][presets]") {
    Game game;
    applyBindingPreset(game.actions, rightHandPreset());

    const ActionDefinition& move = game.actions.definition(game.move);
    CHECK(move.directions == std::vector<Axis2DSource>{Axis2DKeys{Key::Semicolon, Key::K, Key::L, Key::O},
                                                       Axis2DKeys{Key::Left, Key::Right, Key::Down, Key::Up},
                                                       GamepadStick::Left});
    CHECK(game.actions.definition(game.interact).buttons == std::vector<ActionSource>{Key::I});
    // J is on the right half already.
    CHECK(game.actions.isDefault(game.attack));
    CHECK(game.actions.isDefault(game.menu));
}

TEST_CASE("Binding presets: a preset starts from the defaults, and a reset undoes it",
          "[platform][input][presets]") {
    Game game;
    game.actions.bind(game.interact, Key::R); // a rebinding the preset replaces
    game.actions.setBehavior(game.attack, ButtonBehavior{.toggle = true});
    applyBindingPreset(game.actions, rightHandPreset());
    applyBindingPreset(game.actions, leftHandPreset()); // not on top of the right hand's
    CHECK(game.actions.definition(game.interact).buttons == std::vector<ActionSource>{Key::E});
    CHECK(game.actions.definition(game.attack).buttons.front() == ActionSource{Key::F});
    CHECK(game.actions.behavior(game.attack).toggle); // behaviors stay

    applyBindingPreset(game.actions, BindingPreset{.name = "Default", .remaps = {}});
    for (const ActionId id : {game.move, game.attack, game.interact, game.menu, game.zoom}) {
        CHECK(game.actions.isDefault(id));
    }
    applyBindingPreset(game.actions, leftHandPreset());
    game.actions.resetAllToDefaults();
    CHECK(game.actions.isDefault(game.attack));
}

TEST_CASE("Binding presets: conflicts name the actions that share a source", "[platform][input][presets]") {
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, Key::F});
    static_cast<void>(actions.addAxis2D("move", {Axis2DKeys{Key::A, Key::D, Key::S, Key::W}}));
    const ActionId fire = actions.addButton("fire", {Key::J});
    const ActionId turn = actions.addAxis("turn", {AxisSource{.negative = Key::Q, .positive = Key::Space}});
    CHECK(bindingConflicts(actions) == std::vector<BindingConflict>{
                                           {.source = Key::Space, .first = jump, .second = turn},
                                       });

    // The left hand moves J onto F, which jump has.
    applyBindingPreset(actions, leftHandPreset());
    CHECK(bindingConflicts(actions) == std::vector<BindingConflict>{
                                           {.source = Key::F, .first = jump, .second = fire},
                                           {.source = Key::Space, .first = jump, .second = turn},
                                       });
}
