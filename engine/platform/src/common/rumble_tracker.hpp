#pragma once

// The rumbles that run on the gamepads and when each ends
// (docs/architecture/platform-abstraction.md#gamepads, #621). Portable: a window backend starts a rumble on
// the motors, tells the tracker, and stops the motors of the gamepads that update() says ended; tests drive
// it with times.

#include <teserra/core/types.hpp>
#include <teserra/platform/gamepad.hpp>

#include <array>

namespace teserra::platform {

/// Clamps the strengths to 0 to 1 and treats a NaN as 0.
[[nodiscard]] GamepadRumble clampRumble(const GamepadRumble& rumble) noexcept;

/// Whether `rumble` does anything: some strength and some time.
[[nodiscard]] bool isRumbling(const GamepadRumble& rumble) noexcept;

/// Remembers the rumble of every gamepad and counts it down.
class RumbleTracker {
public:
    /// Starts `rumble` (clamped) on `gamepad`, replacing the one that runs. An empty rumble stops it. Returns
    /// whether a rumble runs now.
    bool start(u32 gamepad, const GamepadRumble& rumble) noexcept;
    /// Ends the rumble of `gamepad`.
    void stop(u32 gamepad) noexcept;
    [[nodiscard]] bool active(u32 gamepad) const noexcept { return m_active[gamepad]; }
    /// The rumble that runs on `gamepad` (its seconds are what is left); empty if none.
    [[nodiscard]] const GamepadRumble& current(u32 gamepad) const noexcept { return m_rumbles[gamepad]; }
    /// Counts `seconds` off every rumble and returns a bit for each gamepad whose rumble ended (bit n is
    /// gamepad n), which the caller stops on the device.
    [[nodiscard]] u32 update(f32 seconds) noexcept;
    /// A bit for each gamepad that rumbles.
    [[nodiscard]] u32 activeMask() const noexcept;

private:
    std::array<GamepadRumble, kMaxGamepads> m_rumbles{};
    std::array<bool, kMaxGamepads> m_active{};
};

} // namespace teserra::platform
