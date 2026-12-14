#pragma once

// The motors of a gamepad (#621), implemented once per OS (glfw_rumble_<os>.cpp, selected in CMake): GLFW
// reads gamepads but cannot drive their motors, so this is the part that talks to the OS.

#include <teserra/core/types.hpp>

namespace teserra::platform {

/// Whether the GLFW joystick `jid` is a controller whose motors the OS code can drive.
[[nodiscard]] bool canDriveMotors(int jid);

/// Sets the strengths (0 to 1) of the low and high frequency motors of the joystick `jid`; 0 and 0 stops
/// them. Returns whether the controller took it.
bool setMotors(int jid, f32 low, f32 high);

} // namespace teserra::platform
