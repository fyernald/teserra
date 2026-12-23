#pragma once

// Named input actions (docs/architecture/platform-abstraction.md#input-actions): "jump" and "move" instead of
// Key::Space and Key::W, bound to keys, mouse buttons and gamepads, changeable at run time. Independent of
// the window backend: it reads an Input, so tests drive it with synthetic events.
//
//     InputActions actions;
//     const ActionId jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
//     const ActionId move = actions.addAxis2D("move");
//     actions.bind(move, Axis2DKeys{Key::A, Key::D, Key::S, Key::W});
//     actions.bind(move, GamepadStick::Left);
//
//     actions.update(input);                  // once a frame, after the events
//     if (actions.wasPressed(jump)) { jump(); }
//     position += actions.vector(move) * speed * dt;

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/gamepad.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/mouse_button.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace teserra::platform {

/// One direction of a gamepad axis: the positive or the negative half of a stick axis, or a trigger (whose
/// values are 0 to 1, so only the positive half has any). It reads the axis with its deadzone, from 0 to 1.
struct AxisHalf {
    /// The axis to read.
    GamepadAxis axis = GamepadAxis::LeftX;
    /// Which half: true for the positive values, false for the negative ones.
    bool positive = true;

    /// Whether the axis and the half are equal.
    friend bool operator==(const AxisHalf&, const AxisHalf&) = default;
};

/// What can press a button action: a key, a mouse button, a gamepad button or half of a gamepad axis.
/// Gamepad sources read the action's gamepad (InputActions::setGamepad()).
using ActionSource = std::variant<Key, MouseButton, GamepadButton, AxisHalf>;

/// A 1D axis action's source: -1 while `negative` is pressed, +1 while `positive` is, and the sum if both.
struct AxisSource {
    /// What makes the value -1.
    ActionSource negative;
    /// What makes the value +1.
    ActionSource positive;

    /// Whether both sources are equal.
    friend bool operator==(const AxisSource&, const AxisSource&) = default;
};

/// Four sources that make a direction (+Y up): opposite ones cancel, and a diagonal is normalized to
/// length 1.
struct Axis2DKeys {
    /// What pushes the direction left (-X).
    ActionSource left;
    /// What pushes the direction right (+X).
    ActionSource right;
    /// What pushes the direction down (-Y).
    ActionSource down;
    /// What pushes the direction up (+Y).
    ActionSource up;

    /// Whether the four sources are equal.
    friend bool operator==(const Axis2DKeys&, const Axis2DKeys&) = default;
};

/// A 2D axis action's source: four sources, or a gamepad stick with the radial deadzone of Input::stick().
using Axis2DSource = std::variant<Axis2DKeys, GamepadStick>;

/// What an action reports and which sources it takes.
enum class ActionKind : u8 {
    Button, ///< Down or not, with edges.
    Axis,   ///< One value from -1 to 1.
    Axis2D, ///< A direction of length up to 1.
};

/// Where an action's input comes from the last time: for choosing the prompts a game shows.
enum class InputDevice : u8 {
    KeyboardMouse,
    Gamepad,
};

/// Identifies an action of one InputActions. The default value is none.
struct ActionId {
    /// The position of the action in its InputActions; 0xFFFFFFFF for none.
    u32 index = 0xFFFFFFFFU;

    /// Whether this is the null id, which names no action.
    [[nodiscard]] bool isNull() const noexcept { return index == 0xFFFFFFFFU; }

    /// Whether both ids are the same.
    friend bool operator==(const ActionId&, const ActionId&) = default;
};

/// What an action reports for the frame of the last InputActions::update().
struct ActionState {
    /// A button: a source reaches the press threshold. An axis: its absolute value does.
    bool down = false;
    /// It went down this frame; a tap between two polls still counts.
    bool pressed = false;
    /// It came up this frame.
    bool released = false;
    /// A button: its strongest source, 0 to 1. An axis: -1 to 1. A 2D axis: the length of `vector`.
    f32 value = 0.0F;
    /// A 2D axis: the direction, +Y up, length up to 1. Zero for the other kinds.
    Vec2 vector{0.0F};
    /// A button with a hold time (ButtonBehavior::holdSeconds): how far the hold has come, 0 to 1, for a ring
    /// that fills while the player holds. 0 for an action without one, and 1 once it went down.
    f32 holdProgress = 0.0F;
};

/// How a button action turns the input into its state, for players who cannot hold a key or hit one by
/// accident (accessibility, #610). The default is what the input does.
struct ButtonBehavior {
    /// Each press flips the action: down until pressed again, so a held action (sprint, aim) needs no held
    /// key.
    bool toggle = false;
    /// Seconds the input must be held before the action goes down: a confirm that a slip of the finger does
    /// not make. 0 for none. With `toggle`, the flip comes when the hold completes. Needs update() to be
    /// given the frame's delta.
    f32 holdSeconds = 0.0F;

    /// Whether the toggle and the hold time are equal.
    friend bool operator==(const ButtonBehavior&, const ButtonBehavior&) = default;
};

/// The definition of an action: its name, its kind and the sources of that kind.
struct ActionDefinition {
    /// The name the action is found by.
    std::string name;
    /// The kind of the action, which decides the list of sources it uses.
    ActionKind kind = ActionKind::Button;
    std::vector<ActionSource> buttons;    ///< Button actions.
    std::vector<AxisSource> axes;         ///< Axis actions.
    std::vector<Axis2DSource> directions; ///< 2D axis actions.
};

/// A set of named actions. Define them once, call update() each frame after the Input has processed its
/// events, and query. A plain value: copy it to keep a snapshot.
class InputActions {
public:
    /// How far a source must go to count as pressed: a gamepad axis half or an axis action's value, 0 to 1.
    static constexpr f32 kPressThreshold = 0.5F;

    /// Adds an action of one kind, with its first sources. The name must be new (asserted).
    ActionId addButton(std::string name, std::vector<ActionSource> sources = {});
    /// Adds a 1D axis action, with its first sources.
    ActionId addAxis(std::string name, std::vector<AxisSource> sources = {});
    /// Adds a 2D axis action, with its first sources.
    ActionId addAxis2D(std::string name, std::vector<Axis2DSource> sources = {});

    /// The action named `name`, or a null id.
    [[nodiscard]] ActionId find(std::string_view name) const noexcept;
    /// How many actions there are.
    [[nodiscard]] usize size() const noexcept { return m_actions.size(); }
    /// The definition of an action, with the sources it has now. `id` must be an action of this set
    /// (asserted).
    [[nodiscard]] const ActionDefinition& definition(ActionId id) const;

    /// Adds a source to an action of the matching kind (asserted); one it has already is not added twice.
    void bind(ActionId id, const ActionSource& source);
    /// Adds a source to an axis action; one it has already is not added twice.
    void bind(ActionId id, const AxisSource& source);
    /// Adds a source to a 2D axis action; one it has already is not added twice.
    void bind(ActionId id, const Axis2DSource& source);
    /// Removes a source, if the action has it.
    void unbind(ActionId id, const ActionSource& source);
    /// Removes a source of an axis action, if it has it.
    void unbind(ActionId id, const AxisSource& source);
    /// Removes a source of a 2D axis action, if it has it.
    void unbind(ActionId id, const Axis2DSource& source);
    /// Removes every source of an action, for a rebind that starts over.
    void clear(ActionId id);

    /// The sources an action was defined with (addButton(), addAxis() or addAxis2D()): what a reset goes
    /// back to. Only the sources are meaningful; they never change after the definition.
    [[nodiscard]] const ActionDefinition& defaults(ActionId id) const;
    /// Whether an action has exactly the sources it was defined with, in the same order.
    [[nodiscard]] bool isDefault(ActionId id) const;
    /// Gives an action the sources it was defined with again, for a "reset" button next to a rebind.
    void resetToDefaults(ActionId id);
    /// Does that for every action.
    void resetAllToDefaults();

    /// The gamepad that gamepad sources read; without one (the default), the first connected gamepad.
    void setGamepad(std::optional<u32> gamepad) noexcept { m_gamepad = gamepad; }
    /// The gamepad the gamepad sources read, if one was chosen with setGamepad().
    [[nodiscard]] std::optional<u32> gamepad() const noexcept { return m_gamepad; }

    /// Reads every action's sources from `input`: call it once per frame, after the frame's events.
    /// `deltaSeconds` is the frame's length, which a hold time counts (0 where there is none).
    void update(const Input& input, f32 deltaSeconds = 0.0F);

    /// How a button action turns the input into its state (see ButtonBehavior). Asserts the action is a
    /// button.
    void setBehavior(ActionId id, ButtonBehavior behavior);
    /// The behavior of a button action.
    [[nodiscard]] ButtonBehavior behavior(ActionId id) const;

    /// What the action reported at the last update(). `id` must be an action of this set (asserted).
    [[nodiscard]] const ActionState& state(ActionId id) const;
    /// Whether the action is down.
    [[nodiscard]] bool isDown(ActionId id) const { return state(id).down; }
    /// Whether the action went down in the last update().
    [[nodiscard]] bool wasPressed(ActionId id) const { return state(id).pressed; }
    /// Whether the action came up in the last update().
    [[nodiscard]] bool wasReleased(ActionId id) const { return state(id).released; }
    /// The value of the action: 0 to 1 for a button, -1 to 1 for an axis.
    [[nodiscard]] f32 value(ActionId id) const { return state(id).value; }
    /// The direction of a 2D axis action, +Y up.
    [[nodiscard]] Vec2 vector(ActionId id) const { return state(id).vector; }

    /// The same by name, for code that does not keep ids; a name that is not an action asserts.
    [[nodiscard]] const ActionState& state(std::string_view name) const { return state(requireId(name)); }
    /// Whether the action named `name` is down.
    [[nodiscard]] bool isDown(std::string_view name) const { return state(name).down; }
    /// Whether the action named `name` went down in the last update().
    [[nodiscard]] bool wasPressed(std::string_view name) const { return state(name).pressed; }
    /// Whether the action named `name` came up in the last update().
    [[nodiscard]] bool wasReleased(std::string_view name) const { return state(name).released; }
    /// The value of the action named `name`: 0 to 1 for a button, -1 to 1 for an axis.
    [[nodiscard]] f32 value(std::string_view name) const { return state(name).value; }
    /// The direction of the 2D axis action named `name`, +Y up.
    [[nodiscard]] Vec2 vector(std::string_view name) const { return state(name).vector; }

    /// The device that made the last input: a key, mouse button or mouse move, or a gamepad button or a
    /// stick or trigger past the press threshold. Keyboard and mouse until something else happens.
    [[nodiscard]] InputDevice lastDevice() const noexcept { return m_lastDevice; }

    /// The first source of button action `id` that `device` has: a key or a mouse button for KeyboardMouse,
    /// a gamepad button or an axis half for Gamepad. Nothing if it has none for that device, or if the action
    /// is not a button.
    [[nodiscard]] std::optional<ActionSource> sourceFor(ActionId id, InputDevice device) const;
    /// What to show the player for button action `id` in a prompt such as "Press Cross to jump" (#583): the
    /// label of its first source for the device they used last (lastDevice()), on the kind of controller
    /// the actions read (Input::gamepadKind()). Empty if the action has no source for that device.
    [[nodiscard]] std::string prompt(ActionId id, const Input& input) const;

private:
    struct Action {
        ActionDefinition definition;
        ActionDefinition defaults;
        ActionState state;
        ButtonBehavior behavior;
        // The state of a button behind its behavior: held long enough, and flipped.
        f32 heldSeconds = 0.0F;
        bool held = false;
        bool toggled = false;
    };

    [[nodiscard]] ActionId add(std::string name, ActionKind kind);
    // Turns the raw state of a button into the one its behavior asks for; returns whether a press edge
    // between two polls still counts.
    static bool applyBehavior(Action& action, ActionState& next, bool edgePressed, f32 deltaSeconds);
    [[nodiscard]] ActionId requireId(std::string_view name) const;
    [[nodiscard]] Action& at(ActionId id);
    [[nodiscard]] const Action& at(ActionId id) const;
    // The gamepad that gamepad sources read this frame: the chosen one, or the first connected.
    [[nodiscard]] std::optional<u32> activeGamepad(const Input& input) const noexcept;

    std::vector<Action> m_actions;
    std::optional<u32> m_gamepad;
    InputDevice m_lastDevice = InputDevice::KeyboardMouse;
};

/// The first thing the player pressed in this frame of `input`, for a "press a key to bind" screen: a key, a
/// mouse button, a gamepad button, or a gamepad axis pushed to at least 0.75 (as an AxisHalf), in that order.
/// Nothing if there was none.
[[nodiscard]] std::optional<ActionSource> captureSource(const Input& input);

/// A readable name of `source` for logs and rebind lists: "W", "Mouse Left", "South", "LeftX+".
[[nodiscard]] std::string describe(const ActionSource& source);
/// What is printed on `source` for a player, on a controller of `kind` for a gamepad source: "W",
/// "Mouse Left", "Cross", "RT", "Left Stick Up" (gamepadButtonLabel(), gamepadAxisLabel()).
[[nodiscard]] std::string promptLabel(const ActionSource& source, GamepadKind kind);

} // namespace teserra::platform
