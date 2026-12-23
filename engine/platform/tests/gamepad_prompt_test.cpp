// Button prompts (#583): the kind of a controller from its name, what is printed on its buttons, the kind an
// Input keeps for each gamepad, and the label InputActions gives an action for the device the player uses.

#include <teserra/platform/input_actions.hpp>

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <set>
#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::platform;

namespace {

void frame(Input& input, InputActions& actions, std::initializer_list<Event> events) {
    input.beginFrame();
    for (const Event& event : events) {
        input.processEvent(event);
    }
    actions.update(input);
}

GamepadConnectionChanged connect(u32 gamepad, GamepadKind kind) {
    return {.gamepad = gamepad, .connected = true, .kind = kind};
}

GamepadButtonChanged press(u32 gamepad, GamepadButton button) {
    return {.gamepad = gamepad, .button = button, .down = true};
}

} // namespace

TEST_CASE("gamepadKindFromName: the kind from the names drivers give", "[platform][gamepad][prompt]") {
    CHECK(gamepadKindFromName("Xbox One Controller") == GamepadKind::Xbox);
    CHECK(gamepadKindFromName("XInput Gamepad (GLFW)") == GamepadKind::Xbox);
    CHECK(gamepadKindFromName("PS4 Controller") == GamepadKind::PlayStation);
    CHECK(gamepadKindFromName("Sony DualSense Wireless Controller") == GamepadKind::PlayStation);
    CHECK(gamepadKindFromName("PS4 Controller (XInput)") == GamepadKind::PlayStation);
    CHECK(gamepadKindFromName("Nintendo Switch Pro Controller") == GamepadKind::Nintendo);
    CHECK(gamepadKindFromName("Joy-Con (L/R)") == GamepadKind::Nintendo);
    CHECK(gamepadKindFromName("Steam Deck") == GamepadKind::SteamDeck);
    CHECK(gamepadKindFromName("STEAM DECK") == GamepadKind::SteamDeck);
    CHECK(gamepadKindFromName("Logitech Dual Action") == GamepadKind::Generic);
    CHECK(gamepadKindFromName("") == GamepadKind::Generic);
}

TEST_CASE("gamepadButtonLabel: what each kind prints on its buttons", "[platform][gamepad][prompt]") {
    for (usize kind = 0; kind < kGamepadKindCount; ++kind) {
        std::set<std::string_view> labels;
        for (usize button = 0; button < kGamepadButtonCount; ++button) {
            const std::string_view label =
                gamepadButtonLabel(static_cast<GamepadButton>(button), static_cast<GamepadKind>(kind));
            CAPTURE(kind, button, label);
            CHECK_FALSE(label.empty());
            CHECK(labels.insert(label).second);
        }
        CHECK_FALSE(gamepadKindName(static_cast<GamepadKind>(kind)).empty());
    }
    CHECK(gamepadButtonLabel(GamepadButton::South, GamepadKind::Generic) == "A");
    CHECK(gamepadButtonLabel(GamepadButton::South, GamepadKind::Xbox) == "A");
    CHECK(gamepadButtonLabel(GamepadButton::South, GamepadKind::PlayStation) == "Cross");
    CHECK(gamepadButtonLabel(GamepadButton::North, GamepadKind::PlayStation) == "Triangle");
    // A Switch controller has its letters the other way round: the bottom button is B, the right one A.
    CHECK(gamepadButtonLabel(GamepadButton::South, GamepadKind::Nintendo) == "B");
    CHECK(gamepadButtonLabel(GamepadButton::East, GamepadKind::Nintendo) == "A");
    CHECK(gamepadButtonLabel(GamepadButton::LeftBumper, GamepadKind::SteamDeck) == "L1");
    CHECK(gamepadButtonLabel(GamepadButton::Guide, GamepadKind::SteamDeck) == "Steam");
    CHECK(gamepadButtonLabel(GamepadButton::DpadLeft, GamepadKind::Xbox) == "D-pad Left");
}

TEST_CASE("gamepadAxisLabel: triggers by their own names, sticks with the direction",
          "[platform][gamepad][prompt]") {
    CHECK(gamepadAxisLabel(GamepadAxis::RightTrigger, true, GamepadKind::Xbox) == "RT");
    CHECK(gamepadAxisLabel(GamepadAxis::RightTrigger, true, GamepadKind::PlayStation) == "R2");
    CHECK(gamepadAxisLabel(GamepadAxis::LeftTrigger, true, GamepadKind::Nintendo) == "ZL");
    CHECK(gamepadAxisLabel(GamepadAxis::LeftY, true, GamepadKind::Generic) == "Left Stick Up");
    CHECK(gamepadAxisLabel(GamepadAxis::RightX, false, GamepadKind::SteamDeck) == "Right Stick Left");
}

TEST_CASE("Input: a gamepad keeps the kind it was connected with until it goes",
          "[platform][gamepad][prompt]") {
    Input input;
    CHECK(input.gamepadKind(0) == GamepadKind::Generic);

    input.processEvent(connect(0, GamepadKind::PlayStation));
    input.processEvent(connect(3, GamepadKind::Nintendo));
    CHECK(input.gamepadKind(0) == GamepadKind::PlayStation);
    CHECK(input.gamepadKind(3) == GamepadKind::Nintendo);

    input.processEvent(GamepadConnectionChanged{.gamepad = 0, .connected = false});
    CHECK(input.gamepadKind(0) == GamepadKind::Generic);
    CHECK(input.gamepadKind(3) == GamepadKind::Nintendo);
}

TEST_CASE("promptLabel: keys and mouse buttons as named, gamepad sources as printed",
          "[platform][gamepad][prompt]") {
    CHECK(promptLabel(Key::Space, GamepadKind::PlayStation) == std::string(keyName(Key::Space)));
    CHECK(promptLabel(MouseButton::Left, GamepadKind::Xbox) == "Mouse Left");
    CHECK(promptLabel(GamepadButton::West, GamepadKind::PlayStation) == "Square");
    CHECK(promptLabel(AxisHalf{.axis = GamepadAxis::RightTrigger, .positive = true}, GamepadKind::Generic) ==
          "RT");
}

TEST_CASE("InputActions: sourceFor picks the first source of the device",
          "[platform][input_actions][prompt]") {
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, MouseButton::Right, GamepadButton::South});
    const ActionId fire = actions.addButton("fire", {AxisHalf{.axis = GamepadAxis::RightTrigger}});
    const ActionId move = actions.addAxis("move", {{.negative = Key::A, .positive = Key::D}});

    CHECK(actions.sourceFor(jump, InputDevice::KeyboardMouse) == ActionSource{Key::Space});
    CHECK(actions.sourceFor(jump, InputDevice::Gamepad) == ActionSource{GamepadButton::South});
    CHECK(actions.sourceFor(fire, InputDevice::Gamepad) ==
          ActionSource{AxisHalf{.axis = GamepadAxis::RightTrigger}});
    CHECK_FALSE(actions.sourceFor(fire, InputDevice::KeyboardMouse).has_value());
    CHECK_FALSE(actions.sourceFor(move, InputDevice::KeyboardMouse).has_value()); // not a button
}

TEST_CASE("InputActions: prompt follows the device the player uses and the kind of their gamepad",
          "[platform][input_actions][prompt]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
    const ActionId pause = actions.addButton("pause", {Key::Escape});

    frame(input, actions, {connect(0, GamepadKind::PlayStation)});
    CHECK(actions.prompt(jump, input) == std::string(keyName(Key::Space))); // nothing pressed on the pad yet

    frame(input, actions, {press(0, GamepadButton::East)});
    REQUIRE(actions.lastDevice() == InputDevice::Gamepad);
    CHECK(actions.prompt(jump, input) == "Cross");
    CHECK(actions.prompt(pause, input).empty()); // no gamepad source

    // The prompt follows the gamepad the actions read.
    frame(input, actions, {connect(1, GamepadKind::Nintendo)});
    actions.setGamepad(1u);
    CHECK(actions.prompt(jump, input) == "B");
}
