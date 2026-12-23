#pragma once

// Gamepads with the standard layout (docs/architecture/platform-abstraction.md#gamepads): an Xbox-style
// controller with two sticks, two triggers, four face buttons, two bumpers and a d-pad. The window backend
// maps each supported controller onto it.

#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::platform {

/// Gamepads tracked at once; Gamepad indices are 0 to kMaxGamepads - 1. A gamepad keeps its index while it
/// is connected; the index of a disconnected one is reused by the next one plugged in.
inline constexpr u32 kMaxGamepads = 16;

/// A button of the standard layout. The face buttons are named by position: South is A on an Xbox
/// controller and Cross on a PlayStation one.
enum class GamepadButton : u8 {
    South,
    East,
    West,
    North,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    Guide,
    LeftStick, ///< Pressing the left stick.
    RightStick,
    DpadUp,
    DpadRight,
    DpadDown,
    DpadLeft,
};

/// Number of GamepadButton values; DpadLeft must stay the last enumerator.
inline constexpr usize kGamepadButtonCount = static_cast<usize>(GamepadButton::DpadLeft) + 1;

/// An axis of the standard layout. Stick axes are -1 to 1 with +X right and +Y up (ADR-0024); triggers are
/// 0 (released) to 1 (fully pressed).
enum class GamepadAxis : u8 {
    LeftX,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
};

/// Number of GamepadAxis values; RightTrigger must stay the last enumerator.
inline constexpr usize kGamepadAxisCount = static_cast<usize>(GamepadAxis::RightTrigger) + 1;

/// One of the two sticks.
enum class GamepadStick : u8 {
    Left,
    Right,
};

/// A rumble of a gamepad's two motors (#621): the low frequency one is the heavy motor of the left grip, the
/// high frequency one the light motor of the right grip. A new rumble replaces the one that runs.
struct GamepadRumble {
    /// Strength of the low frequency (heavy) motor, 0 to 1.
    f32 low = 0.0F;
    /// Strength of the high frequency (light) motor, 0 to 1.
    f32 high = 0.0F;
    /// How long it lasts; the platform stops it by itself. 0 or less does not rumble.
    f32 seconds = 0.2F;
};

/// The kind of controller a gamepad is, for the button names a game shows the player (#583). Every kind has
/// the standard layout and reports the same buttons; only what is printed on them differs.
enum class GamepadKind : u8 {
    Generic, ///< Another or an unknown controller: shown with the names of an Xbox controller.
    Xbox,
    PlayStation,
    Nintendo, ///< A Switch controller, whose face buttons are lettered the other way: South is B.
    SteamDeck,
};

/// Number of GamepadKind values; SteamDeck must stay the last enumerator.
inline constexpr usize kGamepadKindCount = static_cast<usize>(GamepadKind::SteamDeck) + 1;

/// English name of `button` for logs and debug UI ("South", "DpadUp").
[[nodiscard]] std::string_view gamepadButtonName(GamepadButton button) noexcept;
/// English name of `axis` for logs and debug UI ("LeftX", "RightTrigger").
[[nodiscard]] std::string_view gamepadAxisName(GamepadAxis axis) noexcept;
/// English name of `kind` for logs and debug UI ("PlayStation", "SteamDeck").
[[nodiscard]] std::string_view gamepadKindName(GamepadKind kind) noexcept;

/// The kind of a controller from the name its driver gives ("PS5 Controller", "Xbox One Controller",
/// "Steam Deck"), case ignored; Generic for a name that says none of them.
[[nodiscard]] GamepadKind gamepadKindFromName(std::string_view name) noexcept;

/// What is printed on `button` of a controller of `kind`, for a prompt: South is "A" on an Xbox controller,
/// "Cross" on a PlayStation one and "B" on a Switch one; LeftBumper is "LB", "L1" or "L".
[[nodiscard]] std::string_view gamepadButtonLabel(GamepadButton button, GamepadKind kind) noexcept;
/// What is printed for one direction of `axis` on a controller of `kind`: a trigger's own name ("RT", "R2",
/// "ZR"; only its positive half has values), or a stick and the direction ("Left Stick Up").
[[nodiscard]] std::string_view gamepadAxisLabel(GamepadAxis axis, bool positive, GamepadKind kind) noexcept;

} // namespace teserra::platform
