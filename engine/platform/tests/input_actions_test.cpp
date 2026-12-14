// Input actions (#620): actions read keys, mouse buttons and gamepads from an Input driven by synthetic
// events, so no window system is needed.

#include <teserra/platform/input_actions.hpp>

#include <teserra/test/assert.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::platform;
using Catch::Approx;

namespace {

// One frame of the main loop: the events, then the actions.
void frame(Input& input, InputActions& actions, std::initializer_list<Event> events = {}) {
    input.beginFrame();
    for (const Event& event : events) {
        input.processEvent(event);
    }
    actions.update(input);
}

KeyChanged keyDown(Key key) {
    return {.key = key, .down = true, .repeat = false};
}

KeyChanged keyUp(Key key) {
    return {.key = key, .down = false, .repeat = false};
}

GamepadConnectionChanged connect(u32 gamepad, bool connected = true) {
    return {.gamepad = gamepad, .connected = connected};
}

GamepadButtonChanged padButton(GamepadButton button, bool down, u32 gamepad = 0) {
    return {.gamepad = gamepad, .button = button, .down = down};
}

GamepadAxisMoved padAxis(GamepadAxis axis, f32 value, u32 gamepad = 0) {
    return {.gamepad = gamepad, .axis = axis, .value = value};
}

// What captureSource() found, or Key::Unknown, which no frame reports.
ActionSource captured(const Input& input) {
    return captureSource(input).value_or(ActionSource{Key::Unknown});
}

#if TESERRA_ENABLE_ASSERTS
// The message of the assertion `action` fails, or nothing.
template <class F>
std::string assertMessage(F&& action) {
    if (const auto failure = test::captureAssert(std::forward<F>(action))) {
        return std::string(failure->message());
    }
    return {};
}
#endif

Axis2DKeys wasd() {
    return {Key::A, Key::D, Key::S, Key::W};
}

} // namespace

TEST_CASE("InputActions: a button action follows any of its sources", "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, GamepadButton::South});

    frame(input, actions, {keyDown(Key::Space)});
    CHECK(actions.isDown(jump));
    CHECK(actions.wasPressed(jump));
    CHECK(actions.value(jump) == 1.0F);

    frame(input, actions);
    CHECK(actions.isDown(jump));
    CHECK_FALSE(actions.wasPressed(jump));

    frame(input, actions, {keyUp(Key::Space)});
    CHECK_FALSE(actions.isDown(jump));
    CHECK(actions.wasReleased(jump));

    frame(input, actions, {connect(0), padButton(GamepadButton::South, true)});
    CHECK(actions.isDown("jump"));
    CHECK(actions.wasPressed("jump"));
}

TEST_CASE("InputActions: a second source pressed while the action is down is not a new press",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, Key::W});

    frame(input, actions, {keyDown(Key::Space)});
    frame(input, actions, {keyDown(Key::W)});
    CHECK(actions.isDown(jump));
    CHECK_FALSE(actions.wasPressed(jump));

    frame(input, actions, {keyUp(Key::Space)});
    CHECK(actions.isDown(jump)); // W still holds it
    CHECK_FALSE(actions.wasReleased(jump));

    frame(input, actions, {keyUp(Key::W)});
    CHECK(actions.wasReleased(jump));
}

TEST_CASE("InputActions: a tap between two polls still reports its press and release",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId fire = actions.addButton("fire", {Key::F});

    frame(input, actions, {keyDown(Key::F), keyUp(Key::F)});

    CHECK_FALSE(actions.isDown(fire));
    CHECK(actions.wasPressed(fire));
    CHECK(actions.wasReleased(fire));
}

TEST_CASE("InputActions: a gamepad trigger is a button once it passes the threshold",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId shoot = actions.addButton("shoot", {AxisHalf{GamepadAxis::RightTrigger, true}});

    frame(input, actions, {connect(0), padAxis(GamepadAxis::RightTrigger, 0.3F)});
    CHECK_FALSE(actions.isDown(shoot));
    CHECK(actions.value(shoot) > 0.0F);

    frame(input, actions, {padAxis(GamepadAxis::RightTrigger, 0.9F)});
    CHECK(actions.isDown(shoot));
    CHECK(actions.wasPressed(shoot));
}

TEST_CASE("InputActions: an axis action is the positive side minus the negative one",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId steer = actions.addAxis(
        "steer", {AxisSource{Key::A, Key::D},
                  AxisSource{AxisHalf{GamepadAxis::LeftX, false}, AxisHalf{GamepadAxis::LeftX, true}}});

    frame(input, actions, {keyDown(Key::D)});
    CHECK(actions.value(steer) == 1.0F);
    CHECK(actions.isDown(steer));

    frame(input, actions, {keyDown(Key::A)}); // opposite keys cancel
    CHECK(actions.value(steer) == 0.0F);
    CHECK_FALSE(actions.isDown(steer));

    frame(input, actions, {keyUp(Key::A), keyUp(Key::D), connect(0), padAxis(GamepadAxis::LeftX, -1.0F)});
    CHECK(actions.value(steer) == Approx(-1.0F));

    frame(input, actions, {keyDown(Key::D)}); // key plus stick: the sum, clamped
    CHECK(actions.value(steer) == Approx(0.0F));
}

TEST_CASE("InputActions: a 2D axis from keys is normalized on a diagonal", "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId move = actions.addAxis2D("move", {wasd()});

    frame(input, actions, {keyDown(Key::W)});
    CHECK(actions.vector(move) == Vec2{0.0F, 1.0F});

    frame(input, actions, {keyDown(Key::D)});
    CHECK(actions.vector(move).x == Approx(0.70710678F));
    CHECK(actions.vector(move).y == Approx(0.70710678F));
    CHECK(actions.value(move) == Approx(1.0F));

    frame(input, actions, {keyDown(Key::S)}); // up and down cancel
    CHECK(actions.vector(move) == Vec2{1.0F, 0.0F});
}

TEST_CASE("InputActions: a stick has its radial deadzone, and keys and the stick add up to at most 1",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId move = actions.addAxis2D("move", {wasd(), GamepadStick::Left});

    frame(input, actions, {connect(0), padAxis(GamepadAxis::LeftX, 0.1F), padAxis(GamepadAxis::LeftY, 0.1F)});
    CHECK(actions.vector(move) == Vec2{0.0F}); // inside the deadzone
    CHECK_FALSE(actions.isDown(move));

    frame(input, actions, {padAxis(GamepadAxis::LeftX, 1.0F), padAxis(GamepadAxis::LeftY, 0.0F)});
    CHECK(actions.vector(move).x == Approx(1.0F));

    frame(input, actions, {keyDown(Key::D)});
    CHECK(math::length(actions.vector(move)) == Approx(1.0F)); // 2 clamped to 1
}

TEST_CASE("InputActions: gamepad sources read nothing without a gamepad, and follow the chosen one",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {GamepadButton::South});

    frame(input, actions, {padButton(GamepadButton::South, true, 1)});
    CHECK_FALSE(actions.isDown(jump)); // not connected

    frame(input, actions, {connect(0), connect(1), padButton(GamepadButton::South, true, 1)});
    CHECK_FALSE(actions.isDown(jump)); // the first connected gamepad is 0

    actions.setGamepad(1U);
    frame(input, actions);
    CHECK(actions.isDown(jump));

    frame(input, actions, {connect(1, false)});
    CHECK_FALSE(actions.isDown(jump));
}

TEST_CASE("InputActions: bind, unbind and clear change the next frame", "[platform][input][actions]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space});

    actions.bind(jump, ActionSource{Key::Enter});
    actions.bind(jump, ActionSource{Key::Enter}); // not added twice
    CHECK(actions.definition(jump).buttons.size() == 2);

    frame(input, actions, {keyDown(Key::Enter)});
    CHECK(actions.isDown(jump));

    actions.unbind(jump, ActionSource{Key::Enter});
    frame(input, actions);
    CHECK_FALSE(actions.isDown(jump));

    actions.clear(jump);
    frame(input, actions, {keyDown(Key::Space)});
    CHECK_FALSE(actions.isDown(jump));
    CHECK(actions.definition(jump).buttons.empty());
}

TEST_CASE("InputActions: find, names and ids", "[platform][input][actions]") {
    InputActions actions;
    const ActionId jump = actions.addButton("jump");
    const ActionId move = actions.addAxis2D("move");

    CHECK(actions.size() == 2);
    CHECK(actions.find("jump") == jump);
    CHECK(actions.find("move") == move);
    CHECK(actions.find("nothing").isNull());
    CHECK(actions.definition(move).kind == ActionKind::Axis2D);
    CHECK(actions.definition(move).name == "move");
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("InputActions: duplicate names, unknown names and the wrong kind assert",
          "[platform][input][actions]") {
    InputActions actions;
    const ActionId jump = actions.addButton("jump");

    CHECK(assertMessage([&] { static_cast<void>(actions.addButton("jump")); }) ==
          "There is an action named 'jump' already");
    CHECK(assertMessage([&] { static_cast<void>(actions.isDown("jumps")); }) ==
          "There is no action named 'jumps'");
    CHECK(assertMessage([&] { actions.bind(jump, Axis2DSource{GamepadStick::Left}); }) ==
          "'jump' is not a 2D axis action");
}
#endif

TEST_CASE("InputActions: lastDevice follows what the player touched", "[platform][input][actions]") {
    Input input;
    InputActions actions;
    CHECK(actions.lastDevice() == InputDevice::KeyboardMouse);

    frame(input, actions, {connect(0), padButton(GamepadButton::South, true)});
    CHECK(actions.lastDevice() == InputDevice::Gamepad);

    frame(input, actions);
    CHECK(actions.lastDevice() == InputDevice::Gamepad); // nothing new

    frame(input, actions, {keyDown(Key::Space)});
    CHECK(actions.lastDevice() == InputDevice::KeyboardMouse);

    frame(input, actions, {MouseMoved{.position = {10.0F, 10.0F}}, MouseMoved{.position = {14.0F, 10.0F}}});
    CHECK(actions.lastDevice() == InputDevice::KeyboardMouse);

    frame(input, actions, {padAxis(GamepadAxis::LeftX, 1.0F)});
    CHECK(actions.lastDevice() == InputDevice::Gamepad);
}

TEST_CASE("captureSource: the first key, mouse button, gamepad button or pushed axis of the frame",
          "[platform][input][actions]") {
    Input input;
    InputActions actions;

    frame(input, actions);
    CHECK_FALSE(captureSource(input).has_value());

    frame(input, actions, {keyDown(Key::Q)});
    REQUIRE(captureSource(input).has_value());
    CHECK(captured(input) == ActionSource{Key::Q});

    frame(input, actions, {MouseButtonChanged{.button = MouseButton::Right, .down = true}});
    CHECK(captured(input) == ActionSource{MouseButton::Right});

    frame(input, actions, {connect(0), padButton(GamepadButton::East, true)});
    CHECK(captured(input) == ActionSource{GamepadButton::East});

    frame(input, actions, {padButton(GamepadButton::East, false), padAxis(GamepadAxis::LeftY, -1.0F)});
    CHECK(captured(input) == ActionSource{AxisHalf{GamepadAxis::LeftY, false}});

    frame(input, actions, {padAxis(GamepadAxis::LeftY, 0.4F)}); // pushed, but not far enough
    CHECK_FALSE(captureSource(input).has_value());
}

TEST_CASE("describe: readable names of sources", "[platform][input][actions]") {
    CHECK(describe(Key::W) == std::string(keyName(Key::W)));
    CHECK(describe(MouseButton::Left) == "Mouse Left");
    CHECK(describe(GamepadButton::South) == "South");
    CHECK(describe(AxisHalf{GamepadAxis::LeftX, false}) == "LeftX-");
    CHECK(describe(AxisHalf{GamepadAxis::RightTrigger, true}) == "RightTrigger+");
}

TEST_CASE("InputActions: a rebind can be reset to the sources an action was defined with",
          "[platform][input][actions]") {
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
    const ActionId move = actions.addAxis("move", {AxisSource{.negative = Key::A, .positive = Key::D}});
    const ActionId walk = actions.addAxis2D("walk", {GamepadStick::Left});
    CHECK(actions.isDefault(jump));
    CHECK(actions.isDefault(move));
    CHECK(actions.isDefault(walk));
    CHECK(actions.defaults(jump).buttons.size() == 2);

    SECTION("one action goes back and the others keep their rebinds") {
        actions.clear(jump);
        actions.bind(jump, Key::J);
        actions.clear(move);
        CHECK_FALSE(actions.isDefault(jump));
        CHECK_FALSE(actions.isDefault(move));

        actions.resetToDefaults(jump);
        CHECK(actions.isDefault(jump));
        CHECK(actions.definition(jump).buttons == actions.defaults(jump).buttons);
        CHECK_FALSE(actions.isDefault(move));
        CHECK(actions.definition(move).axes.empty());
    }
    SECTION("all go back") {
        actions.bind(jump, Key::J);
        actions.clear(move);
        actions.bind(walk,
                     Axis2DKeys{.left = Key::Left, .right = Key::Right, .down = Key::Down, .up = Key::Up});

        actions.resetAllToDefaults();
        CHECK(actions.isDefault(jump));
        CHECK(actions.isDefault(move));
        CHECK(actions.isDefault(walk));
        CHECK(actions.definition(jump).buttons.size() == 2);
        CHECK(actions.definition(walk).directions.size() == 1);
    }
    SECTION("the defaults do not follow a rebind, and a reset works on what the action reads") {
        actions.clear(jump);
        actions.bind(jump, Key::J);
        CHECK(actions.defaults(jump).buttons.size() == 2);

        Input input;
        actions.resetToDefaults(jump);
        frame(input, actions, {keyDown(Key::Space)});
        CHECK(actions.isDown(jump));
    }
}

// ---- behaviors for accessibility (#610) -------------------------------------------------------------------

namespace {

// One frame of the main loop that is `seconds` long.
void timedFrame(Input& input, InputActions& actions, f32 seconds, std::initializer_list<Event> events = {}) {
    input.beginFrame();
    for (const Event& event : events) {
        input.processEvent(event);
    }
    actions.update(input, seconds);
}

} // namespace

TEST_CASE("InputActions: a toggle action goes down on a press and up on the next, with no key held",
          "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId sprint = actions.addButton("sprint", {Key::LeftShift});
    CHECK(actions.behavior(sprint) == ButtonBehavior{});
    actions.setBehavior(sprint, {.toggle = true});

    timedFrame(input, actions, 0.016F);
    CHECK_FALSE(actions.isDown(sprint));
    timedFrame(input, actions, 0.016F, {keyDown(Key::LeftShift)});
    CHECK(actions.isDown(sprint));
    CHECK(actions.wasPressed(sprint));
    CHECK(actions.value(sprint) == Approx(1.0F));
    timedFrame(input, actions, 0.016F, {keyUp(Key::LeftShift)}); // the key is let go: still down
    CHECK(actions.isDown(sprint));
    CHECK_FALSE(actions.wasPressed(sprint));
    CHECK_FALSE(actions.wasReleased(sprint));
    timedFrame(input, actions, 0.016F);
    CHECK(actions.isDown(sprint));
    timedFrame(input, actions, 0.016F, {keyDown(Key::LeftShift)}); // pressed again: off
    CHECK_FALSE(actions.isDown(sprint));
    CHECK(actions.wasReleased(sprint));
    CHECK(actions.value(sprint) == Approx(0.0F));
    timedFrame(input, actions, 0.016F, {keyUp(Key::LeftShift)});
    CHECK_FALSE(actions.isDown(sprint));
}

TEST_CASE("InputActions: a tap between two polls flips a toggle", "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId aim = actions.addButton("aim", {MouseButton::Right});
    actions.setBehavior(aim, {.toggle = true});
    timedFrame(input, actions, 0.016F,
               {MouseButtonChanged{.button = MouseButton::Right, .down = true},
                MouseButtonChanged{.button = MouseButton::Right, .down = false}});
    CHECK(actions.isDown(aim)); // the tap turned it on
    CHECK(actions.wasPressed(aim));
}

TEST_CASE("InputActions: a hold time makes the action go down once the input was held that long",
          "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId confirm = actions.addButton("confirm", {Key::Enter});
    actions.setBehavior(confirm, {.holdSeconds = 0.5F});

    timedFrame(input, actions, 0.1F, {keyDown(Key::Enter)});
    CHECK_FALSE(actions.isDown(confirm));
    CHECK(actions.state(confirm).holdProgress == Approx(0.2F));
    timedFrame(input, actions, 0.2F);
    CHECK_FALSE(actions.isDown(confirm));
    CHECK(actions.state(confirm).holdProgress == Approx(0.6F));
    timedFrame(input, actions, 0.25F); // 0.55 s: held long enough
    CHECK(actions.isDown(confirm));
    CHECK(actions.wasPressed(confirm));
    CHECK(actions.state(confirm).holdProgress == Approx(1.0F));
    timedFrame(input, actions, 0.1F);
    CHECK(actions.isDown(confirm));
    CHECK_FALSE(actions.wasPressed(confirm)); // only once
    timedFrame(input, actions, 0.1F, {keyUp(Key::Enter)});
    CHECK_FALSE(actions.isDown(confirm));
    CHECK(actions.wasReleased(confirm));
    CHECK(actions.state(confirm).holdProgress == Approx(0.0F));
}

TEST_CASE("InputActions: letting go early, or a tap, never makes a hold action go down",
          "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId confirm = actions.addButton("confirm", {Key::Enter});
    actions.setBehavior(confirm, {.holdSeconds = 0.5F});
    timedFrame(input, actions, 0.3F, {keyDown(Key::Enter)});
    timedFrame(input, actions, 0.1F, {keyUp(Key::Enter)}); // let go at 0.4 s
    CHECK_FALSE(actions.wasPressed(confirm));
    // The time starts over with the next press.
    timedFrame(input, actions, 0.3F, {keyDown(Key::Enter)});
    CHECK_FALSE(actions.isDown(confirm));
    CHECK(actions.state(confirm).holdProgress == Approx(0.6F));
    timedFrame(input, actions, 0.1F, {keyUp(Key::Enter)});
    timedFrame(input, actions, 0.016F, {keyDown(Key::Enter), keyUp(Key::Enter)}); // a tap in one frame
    CHECK_FALSE(actions.isDown(confirm));
    CHECK_FALSE(actions.wasPressed(confirm));
}

TEST_CASE("InputActions: a toggle with a hold time flips when the hold completes",
          "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId aim = actions.addButton("aim", {Key::Q});
    actions.setBehavior(aim, {.toggle = true, .holdSeconds = 0.3F});
    timedFrame(input, actions, 0.2F, {keyDown(Key::Q)});
    CHECK_FALSE(actions.isDown(aim));
    timedFrame(input, actions, 0.2F);
    CHECK(actions.isDown(aim)); // 0.4 s: held long enough, flipped on
    timedFrame(input, actions, 0.2F);
    CHECK(actions.isDown(aim)); // still held: no second flip
    timedFrame(input, actions, 0.2F, {keyUp(Key::Q)});
    CHECK(actions.isDown(aim)); // let go: stays on
    timedFrame(input, actions, 0.2F, {keyDown(Key::Q)});
    timedFrame(input, actions, 0.2F);
    CHECK_FALSE(actions.isDown(aim)); // held again: flipped off
}

TEST_CASE("InputActions: setBehavior resets the state behind it, and an axis has none",
          "[platform][input_actions][behavior]") {
    Input input;
    InputActions actions;
    const ActionId sprint = actions.addButton("sprint", {Key::LeftShift});
    actions.setBehavior(sprint, {.toggle = true});
    timedFrame(input, actions, 0.016F, {keyDown(Key::LeftShift)});
    CHECK(actions.isDown(sprint));
    actions.setBehavior(sprint, {}); // back to the plain behavior
    timedFrame(input, actions, 0.016F);
    CHECK(actions.isDown(sprint)); // the key is still held
    timedFrame(input, actions, 0.016F, {keyUp(Key::LeftShift)});
    CHECK_FALSE(actions.isDown(sprint));
#if TESERRA_ENABLE_ASSERTS
    const ActionId move = actions.addAxis("move");
    CHECK_FALSE(assertMessage([&] { actions.setBehavior(move, {.toggle = true}); }).empty());
#endif
}
