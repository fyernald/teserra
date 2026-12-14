// Gamepad motors on Linux: not driven yet (the kernel's force feedback interface, evdev, comes later), so
// no controller rumbles and Platform::canRumble() says so.

#include "glfw/glfw_rumble.hpp"

namespace teserra::platform {

bool canDriveMotors(int /*jid*/) {
    return false;
}

bool setMotors(int /*jid*/, f32 /*low*/, f32 /*high*/) {
    return false;
}

} // namespace teserra::platform
