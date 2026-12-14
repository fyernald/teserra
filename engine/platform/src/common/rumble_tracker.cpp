#include "common/rumble_tracker.hpp"

#include <algorithm>
#include <cmath>

namespace teserra::platform {

namespace {

f32 strength(f32 value) noexcept {
    return std::isnan(value) ? 0.0F : std::clamp(value, 0.0F, 1.0F);
}

} // namespace

GamepadRumble clampRumble(const GamepadRumble& rumble) noexcept {
    return {.low = strength(rumble.low),
            .high = strength(rumble.high),
            .seconds = std::isnan(rumble.seconds) ? 0.0F : rumble.seconds};
}

bool isRumbling(const GamepadRumble& rumble) noexcept {
    return (rumble.low > 0.0F || rumble.high > 0.0F) && rumble.seconds > 0.0F;
}

bool RumbleTracker::start(u32 gamepad, const GamepadRumble& rumble) noexcept {
    const GamepadRumble clamped = clampRumble(rumble);
    if (!isRumbling(clamped)) {
        stop(gamepad);
        return false;
    }
    m_rumbles[gamepad] = clamped;
    m_active[gamepad] = true;
    return true;
}

void RumbleTracker::stop(u32 gamepad) noexcept {
    m_rumbles[gamepad] = {};
    m_active[gamepad] = false;
}

u32 RumbleTracker::update(f32 seconds) noexcept {
    u32 ended = 0;
    for (u32 gamepad = 0; gamepad < kMaxGamepads; ++gamepad) {
        if (!m_active[gamepad]) {
            continue;
        }
        m_rumbles[gamepad].seconds -= seconds;
        if (m_rumbles[gamepad].seconds <= 0.0F) {
            stop(gamepad);
            ended |= 1U << gamepad;
        }
    }
    return ended;
}

u32 RumbleTracker::activeMask() const noexcept {
    u32 mask = 0;
    for (u32 gamepad = 0; gamepad < kMaxGamepads; ++gamepad) {
        if (m_active[gamepad]) {
            mask |= 1U << gamepad;
        }
    }
    return mask;
}

} // namespace teserra::platform
