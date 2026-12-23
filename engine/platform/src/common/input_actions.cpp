#include <teserra/platform/input_actions.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::platform {

namespace {

// How far a gamepad axis must be pushed for captureSource() to take it.
constexpr f32 kCaptureThreshold = 0.75F;

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

// What the player has to do with `source` this frame, in input's terms: how far it is pressed, 0 to 1.
f32 sourceValue(const Input& input, std::optional<u32> pad, const ActionSource& source) {
    return std::visit(
        Overloaded{
            [&](Key key) { return input.isDown(key) ? 1.0F : 0.0F; },
            [&](MouseButton button) { return input.isDown(button) ? 1.0F : 0.0F; },
            [&](GamepadButton button) { return pad && input.isDown(*pad, button) ? 1.0F : 0.0F; },
            [&](const AxisHalf& half) {
                if (!pad) {
                    return 0.0F;
                }
                const f32 value = input.axis(*pad, half.axis);
                return std::max(half.positive ? value : -value, 0.0F);
            },
        },
        source);
}

// Whether `source` itself went down this frame, even for a tap between two polls. Axis halves have no edges
// of their own; the action's own state change covers them.
bool sourcePressedEdge(const Input& input, std::optional<u32> pad, const ActionSource& source) {
    return std::visit(Overloaded{
                          [&](Key key) { return input.wasPressed(key); },
                          [&](MouseButton button) { return input.wasPressed(button); },
                          [&](GamepadButton button) { return pad && input.wasPressed(*pad, button); },
                          [](const AxisHalf&) { return false; },
                      },
                      source);
}

Vec2 clampLength(Vec2 vector) {
    const f32 length = math::length(vector);
    return length > 1.0F ? vector / length : vector;
}

Vec2 directionOf(const Input& input, std::optional<u32> pad, const Axis2DSource& source) {
    if (const auto* sticks = std::get_if<GamepadStick>(&source)) {
        return pad ? input.stick(*pad, *sticks) : Vec2{0.0F};
    }
    const auto& keys = std::get<Axis2DKeys>(source);
    return {sourceValue(input, pad, keys.right) - sourceValue(input, pad, keys.left),
            sourceValue(input, pad, keys.up) - sourceValue(input, pad, keys.down)};
}

template <class Source>
void addOnce(std::vector<Source>& sources, const Source& source) {
    if (std::ranges::find(sources, source) == sources.end()) {
        sources.push_back(source);
    }
}

template <class Source>
void removeOne(std::vector<Source>& sources, const Source& source) {
    std::erase(sources, source);
}

} // namespace

ActionId InputActions::add(std::string name, ActionKind kind) {
    TESERRA_ASSERT(find(name).isNull(), "There is an action named '{}' already", name);
    // Not an aggregate initializer: GCC warns about the vectors that are left empty.
    Action action;
    action.definition.name = std::move(name);
    action.definition.kind = kind;
    m_actions.push_back(std::move(action));
    return {.index = static_cast<u32>(m_actions.size() - 1)};
}

ActionId InputActions::addButton(std::string name, std::vector<ActionSource> sources) {
    const ActionId id = add(std::move(name), ActionKind::Button);
    at(id).definition.buttons = std::move(sources);
    at(id).defaults = at(id).definition;
    return id;
}

ActionId InputActions::addAxis(std::string name, std::vector<AxisSource> sources) {
    const ActionId id = add(std::move(name), ActionKind::Axis);
    at(id).definition.axes = std::move(sources);
    at(id).defaults = at(id).definition;
    return id;
}

ActionId InputActions::addAxis2D(std::string name, std::vector<Axis2DSource> sources) {
    const ActionId id = add(std::move(name), ActionKind::Axis2D);
    at(id).definition.directions = std::move(sources);
    at(id).defaults = at(id).definition;
    return id;
}

ActionId InputActions::find(std::string_view name) const noexcept {
    for (usize index = 0; index < m_actions.size(); ++index) {
        if (m_actions[index].definition.name == name) {
            return {.index = static_cast<u32>(index)};
        }
    }
    return {};
}

ActionId InputActions::requireId(std::string_view name) const {
    const ActionId id = find(name);
    TESERRA_ASSERT(!id.isNull(), "There is no action named '{}'", name);
    return id;
}

InputActions::Action& InputActions::at(ActionId id) {
    TESERRA_ASSERT(id.index < m_actions.size(), "Action id {} is not an action of this set", id.index);
    return m_actions[id.index];
}

const InputActions::Action& InputActions::at(ActionId id) const {
    TESERRA_ASSERT(id.index < m_actions.size(), "Action id {} is not an action of this set", id.index);
    return m_actions[id.index];
}

const ActionDefinition& InputActions::definition(ActionId id) const {
    return at(id).definition;
}

const ActionState& InputActions::state(ActionId id) const {
    return at(id).state;
}

void InputActions::bind(ActionId id, const ActionSource& source) {
    ActionDefinition& definition = at(id).definition;
    TESERRA_ASSERT(definition.kind == ActionKind::Button, "'{}' is not a button action", definition.name);
    addOnce(definition.buttons, source);
}

void InputActions::bind(ActionId id, const AxisSource& source) {
    ActionDefinition& definition = at(id).definition;
    TESERRA_ASSERT(definition.kind == ActionKind::Axis, "'{}' is not an axis action", definition.name);
    addOnce(definition.axes, source);
}

void InputActions::bind(ActionId id, const Axis2DSource& source) {
    ActionDefinition& definition = at(id).definition;
    TESERRA_ASSERT(definition.kind == ActionKind::Axis2D, "'{}' is not a 2D axis action", definition.name);
    addOnce(definition.directions, source);
}

void InputActions::unbind(ActionId id, const ActionSource& source) {
    removeOne(at(id).definition.buttons, source);
}

void InputActions::unbind(ActionId id, const AxisSource& source) {
    removeOne(at(id).definition.axes, source);
}

void InputActions::unbind(ActionId id, const Axis2DSource& source) {
    removeOne(at(id).definition.directions, source);
}

void InputActions::clear(ActionId id) {
    ActionDefinition& definition = at(id).definition;
    definition.buttons.clear();
    definition.axes.clear();
    definition.directions.clear();
}

const ActionDefinition& InputActions::defaults(ActionId id) const {
    return at(id).defaults;
}

bool InputActions::isDefault(ActionId id) const {
    const Action& action = at(id);
    return action.definition.buttons == action.defaults.buttons &&
           action.definition.axes == action.defaults.axes &&
           action.definition.directions == action.defaults.directions;
}

void InputActions::resetToDefaults(ActionId id) {
    Action& action = at(id);
    action.definition.buttons = action.defaults.buttons;
    action.definition.axes = action.defaults.axes;
    action.definition.directions = action.defaults.directions;
}

void InputActions::resetAllToDefaults() {
    for (Action& action : m_actions) {
        action.definition.buttons = action.defaults.buttons;
        action.definition.axes = action.defaults.axes;
        action.definition.directions = action.defaults.directions;
    }
}

bool InputActions::applyBehavior(Action& action, ActionState& next, bool edgePressed, f32 deltaSeconds) {
    const ButtonBehavior& behavior = action.behavior;
    const bool rawDown = next.down;
    const bool wasHeld = action.held;
    bool heldDown = rawDown;
    bool pressEdge = !wasHeld && (rawDown || edgePressed);
    if (behavior.holdSeconds > 0.0F) {
        // The input counts while it is down, and the action goes down once it was down for the hold time.
        action.heldSeconds = rawDown ? action.heldSeconds + deltaSeconds : 0.0F;
        heldDown = rawDown && action.heldSeconds >= behavior.holdSeconds;
        pressEdge = heldDown && !wasHeld;
        next.holdProgress = heldDown ? 1.0F : std::min(action.heldSeconds / behavior.holdSeconds, 1.0F);
        edgePressed = false; // a tap is not a hold
    }
    action.held = heldDown;
    if (behavior.toggle) {
        if (pressEdge) {
            action.toggled = !action.toggled;
        }
        next.down = action.toggled;
        next.value = next.down ? 1.0F : 0.0F;
        return false; // the flip above is the press
    }
    next.down = heldDown;
    if (!heldDown) {
        next.value = 0.0F;
    }
    return edgePressed;
}

void InputActions::setBehavior(ActionId id, ButtonBehavior behavior) {
    Action& action = at(id);
    TESERRA_ASSERT(action.definition.kind == ActionKind::Button, "only a button action has a behavior");
    action.behavior = behavior;
    action.heldSeconds = 0.0F;
    action.held = false;
    action.toggled = false;
}

ButtonBehavior InputActions::behavior(ActionId id) const {
    return at(id).behavior;
}

void InputActions::update(const Input& input, f32 deltaSeconds) {
    const std::optional<u32> pad = activeGamepad(input);
    for (Action& action : m_actions) {
        const ActionDefinition& definition = action.definition;
        ActionState next;
        bool edgePressed = false;
        switch (definition.kind) {
            case ActionKind::Button:
                for (const ActionSource& source : definition.buttons) {
                    next.value = std::max(next.value, sourceValue(input, pad, source));
                    edgePressed = edgePressed || sourcePressedEdge(input, pad, source);
                }
                next.down = next.value >= kPressThreshold;
                break;
            case ActionKind::Axis:
                for (const AxisSource& source : definition.axes) {
                    next.value +=
                        sourceValue(input, pad, source.positive) - sourceValue(input, pad, source.negative);
                    edgePressed = edgePressed || sourcePressedEdge(input, pad, source.negative) ||
                                  sourcePressedEdge(input, pad, source.positive);
                }
                next.value = std::clamp(next.value, -1.0F, 1.0F);
                next.down = std::abs(next.value) >= kPressThreshold;
                break;
            case ActionKind::Axis2D:
                for (const Axis2DSource& source : definition.directions) {
                    next.vector += directionOf(input, pad, source);
                }
                next.vector = clampLength(next.vector);
                next.value = math::length(next.vector);
                next.down = next.value >= kPressThreshold;
                break;
        }
        if (definition.kind == ActionKind::Button &&
            (action.behavior.toggle || action.behavior.holdSeconds > 0.0F)) {
            edgePressed = applyBehavior(action, next, edgePressed, deltaSeconds);
        }
        // A press is a new press only when the action was not down already (a second key does not count). A
        // tap between two polls ends the frame up, and still reports its press and its release.
        const bool wasDown = action.state.down;
        next.pressed = !wasDown && (next.down || edgePressed);
        next.released = wasDown ? !next.down : (next.pressed && !next.down);
        action.state = next;
    }

    // The device behind the latest input.
    bool keyboardMouse =
        input.mouseDelta() != Vec2{0.0F} || input.scrollDelta() != Vec2{0.0F} || !input.text().empty();
    for (usize index = 1; index < kKeyCount && !keyboardMouse; ++index) {
        keyboardMouse = input.wasPressed(static_cast<Key>(index));
    }
    for (usize index = 0; index < kMouseButtonCount && !keyboardMouse; ++index) {
        keyboardMouse = input.wasPressed(static_cast<MouseButton>(index));
    }
    bool gamepad = false;
    if (pad) {
        for (usize index = 0; index < kGamepadButtonCount && !gamepad; ++index) {
            gamepad = input.wasPressed(*pad, static_cast<GamepadButton>(index));
        }
        for (usize index = 0; index < kGamepadAxisCount && !gamepad; ++index) {
            gamepad = std::abs(input.axis(*pad, static_cast<GamepadAxis>(index))) >= kPressThreshold;
        }
    }
    if (gamepad) {
        m_lastDevice = InputDevice::Gamepad;
    } else if (keyboardMouse) {
        m_lastDevice = InputDevice::KeyboardMouse;
    }
}

std::optional<u32> InputActions::activeGamepad(const Input& input) const noexcept {
    return m_gamepad ? m_gamepad : input.firstGamepad();
}

std::optional<ActionSource> InputActions::sourceFor(ActionId id, InputDevice device) const {
    const ActionDefinition& definition = at(id).definition;
    if (definition.kind != ActionKind::Button) {
        return std::nullopt;
    }
    const auto found = std::ranges::find_if(definition.buttons, [device](const ActionSource& source) {
        const bool gamepadSource =
            std::holds_alternative<GamepadButton>(source) || std::holds_alternative<AxisHalf>(source);
        return gamepadSource == (device == InputDevice::Gamepad);
    });
    if (found == definition.buttons.end()) {
        return std::nullopt;
    }
    return *found;
}

std::string InputActions::prompt(ActionId id, const Input& input) const {
    const std::optional<ActionSource> source = sourceFor(id, m_lastDevice);
    if (!source) {
        return {};
    }
    const std::optional<u32> pad = activeGamepad(input);
    return promptLabel(*source, pad ? input.gamepadKind(*pad) : GamepadKind::Generic);
}

std::optional<ActionSource> captureSource(const Input& input) {
    for (usize index = 1; index < kKeyCount; ++index) {
        if (input.wasPressed(static_cast<Key>(index))) {
            return static_cast<Key>(index);
        }
    }
    for (usize index = 0; index < kMouseButtonCount; ++index) {
        if (input.wasPressed(static_cast<MouseButton>(index))) {
            return static_cast<MouseButton>(index);
        }
    }
    const std::optional<u32> pad = input.firstGamepad();
    if (!pad) {
        return std::nullopt;
    }
    for (usize index = 0; index < kGamepadButtonCount; ++index) {
        if (input.wasPressed(*pad, static_cast<GamepadButton>(index))) {
            return static_cast<GamepadButton>(index);
        }
    }
    for (usize index = 0; index < kGamepadAxisCount; ++index) {
        const auto axis = static_cast<GamepadAxis>(index);
        const f32 value = input.axis(*pad, axis);
        if (std::abs(value) >= kCaptureThreshold) {
            return AxisHalf{.axis = axis, .positive = value > 0.0F};
        }
    }
    return std::nullopt;
}

std::string describe(const ActionSource& source) {
    return std::visit(Overloaded{
                          [](Key key) { return std::string(keyName(key)); },
                          [](MouseButton button) { return "Mouse " + std::string(mouseButtonName(button)); },
                          [](GamepadButton button) { return std::string(gamepadButtonName(button)); },
                          [](const AxisHalf& half) {
                              return std::string(gamepadAxisName(half.axis)) + (half.positive ? "+" : "-");
                          },
                      },
                      source);
}

std::string promptLabel(const ActionSource& source, GamepadKind kind) {
    if (const auto* button = std::get_if<GamepadButton>(&source)) {
        return std::string(gamepadButtonLabel(*button, kind));
    }
    if (const auto* half = std::get_if<AxisHalf>(&source)) {
        return std::string(gamepadAxisLabel(half->axis, half->positive, kind));
    }
    // Keys and mouse buttons read the same everywhere.
    return describe(source);
}

} // namespace teserra::platform
