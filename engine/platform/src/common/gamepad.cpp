#include <teserra/platform/gamepad.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <array>
#include <cctype>

namespace teserra::platform {

namespace {

using ButtonLabels = std::array<std::string_view, kGamepadButtonCount>;

// What is printed on each button, in GamepadButton order, for each GamepadKind. The face buttons are by
// position (South, East, West, North), so a Switch controller's letters come out swapped against an Xbox one.
constexpr std::array<ButtonLabels, kGamepadKindCount> kButtonLabels{{
    // Generic, shown as an Xbox controller.
    {"A", "B", "X", "Y", "LB", "RB", "View", "Menu", "Xbox", "LS", "RS", "D-pad Up", "D-pad Right",
     "D-pad Down", "D-pad Left"},
    // Xbox
    {"A", "B", "X", "Y", "LB", "RB", "View", "Menu", "Xbox", "LS", "RS", "D-pad Up", "D-pad Right",
     "D-pad Down", "D-pad Left"},
    // PlayStation
    {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "Share", "Options", "PS", "L3", "R3", "D-pad Up",
     "D-pad Right", "D-pad Down", "D-pad Left"},
    // Nintendo
    {"B", "A", "Y", "X", "L", "R", "-", "+", "Home", "L Stick", "R Stick", "D-pad Up", "D-pad Right",
     "D-pad Down", "D-pad Left"},
    // SteamDeck
    {"A", "B", "X", "Y", "L1", "R1", "View", "Menu", "Steam", "L3", "R3", "D-pad Up", "D-pad Right",
     "D-pad Down", "D-pad Left"},
}};

// The left and right trigger of each GamepadKind.
constexpr std::array<std::array<std::string_view, 2>, kGamepadKindCount> kTriggerLabels{{
    {"LT", "RT"},
    {"LT", "RT"},
    {"L2", "R2"},
    {"ZL", "ZR"},
    {"L2", "R2"},
}};

// The words of a controller's name that tell its kind, lower case. The first kind with a match wins: a
// PlayStation pad that a driver shows through XInput ("PS4 Controller (XInput)") still has its own buttons.
struct KindWords {
    GamepadKind kind;
    std::array<std::string_view, 6> words;
};

constexpr std::array<KindWords, 4> kKindWords{{
    {GamepadKind::SteamDeck, {"steam deck"}},
    {GamepadKind::PlayStation, {"playstation", "dualshock", "dualsense", "ps3", "ps4", "ps5"}},
    {GamepadKind::Nintendo, {"nintendo", "switch", "joy-con", "joycon"}},
    {GamepadKind::Xbox, {"xbox", "xinput", "x-box"}},
}};

bool containsWord(std::string_view text, std::string_view word) {
    return !word.empty() &&
           std::ranges::search(text, word, [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
           }).begin() != text.end();
}

usize kindIndex(GamepadKind kind) {
    const auto index = static_cast<usize>(kind);
    TESERRA_ASSERT(index < kGamepadKindCount, "Invalid GamepadKind value {}", index);
    return index;
}

} // namespace

std::string_view gamepadButtonName(GamepadButton button) noexcept {
    switch (button) {
        case GamepadButton::South:
            return "South";
        case GamepadButton::East:
            return "East";
        case GamepadButton::West:
            return "West";
        case GamepadButton::North:
            return "North";
        case GamepadButton::LeftBumper:
            return "LeftBumper";
        case GamepadButton::RightBumper:
            return "RightBumper";
        case GamepadButton::Back:
            return "Back";
        case GamepadButton::Start:
            return "Start";
        case GamepadButton::Guide:
            return "Guide";
        case GamepadButton::LeftStick:
            return "LeftStick";
        case GamepadButton::RightStick:
            return "RightStick";
        case GamepadButton::DpadUp:
            return "DpadUp";
        case GamepadButton::DpadRight:
            return "DpadRight";
        case GamepadButton::DpadDown:
            return "DpadDown";
        case GamepadButton::DpadLeft:
            return "DpadLeft";
    }
    TESERRA_UNREACHABLE("Invalid GamepadButton value {}", static_cast<usize>(button));
}

std::string_view gamepadAxisName(GamepadAxis axis) noexcept {
    switch (axis) {
        case GamepadAxis::LeftX:
            return "LeftX";
        case GamepadAxis::LeftY:
            return "LeftY";
        case GamepadAxis::RightX:
            return "RightX";
        case GamepadAxis::RightY:
            return "RightY";
        case GamepadAxis::LeftTrigger:
            return "LeftTrigger";
        case GamepadAxis::RightTrigger:
            return "RightTrigger";
    }
    TESERRA_UNREACHABLE("Invalid GamepadAxis value {}", static_cast<usize>(axis));
}

std::string_view gamepadKindName(GamepadKind kind) noexcept {
    switch (kind) {
        case GamepadKind::Generic:
            return "Generic";
        case GamepadKind::Xbox:
            return "Xbox";
        case GamepadKind::PlayStation:
            return "PlayStation";
        case GamepadKind::Nintendo:
            return "Nintendo";
        case GamepadKind::SteamDeck:
            return "SteamDeck";
    }
    TESERRA_UNREACHABLE("Invalid GamepadKind value {}", static_cast<usize>(kind));
}

GamepadKind gamepadKindFromName(std::string_view name) noexcept {
    for (const KindWords& entry : kKindWords) {
        if (std::ranges::any_of(entry.words,
                                [&](std::string_view word) { return containsWord(name, word); })) {
            return entry.kind;
        }
    }
    return GamepadKind::Generic;
}

std::string_view gamepadButtonLabel(GamepadButton button, GamepadKind kind) noexcept {
    const auto index = static_cast<usize>(button);
    TESERRA_ASSERT(index < kGamepadButtonCount, "Invalid GamepadButton value {}", index);
    return kButtonLabels[kindIndex(kind)][index];
}

std::string_view gamepadAxisLabel(GamepadAxis axis, bool positive, GamepadKind kind) noexcept {
    switch (axis) {
        case GamepadAxis::LeftX:
            return positive ? "Left Stick Right" : "Left Stick Left";
        case GamepadAxis::LeftY:
            return positive ? "Left Stick Up" : "Left Stick Down";
        case GamepadAxis::RightX:
            return positive ? "Right Stick Right" : "Right Stick Left";
        case GamepadAxis::RightY:
            return positive ? "Right Stick Up" : "Right Stick Down";
        case GamepadAxis::LeftTrigger:
            return kTriggerLabels[kindIndex(kind)][0];
        case GamepadAxis::RightTrigger:
            return kTriggerLabels[kindIndex(kind)][1];
    }
    TESERRA_UNREACHABLE("Invalid GamepadAxis value {}", static_cast<usize>(axis));
}

} // namespace teserra::platform
