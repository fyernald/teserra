#pragma once

// The bearer's dash (#471): a short burst that no blow reaches, then a wait. Its steps go through walk(),
// whose sweep stops at the first wall at any speed, so a dash never ends inside one.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <algorithm>

namespace lantern {

struct Dash {
    teserra::Vec2 way{1.0F, 0.0F};
    teserra::f32 left = 0.0F; ///< seconds of the burst still to go
    teserra::f32 safe = 0.0F; ///< seconds nothing hurts
    teserra::f32 wait = 0.0F; ///< seconds until the next one

    /// Passes `dt` seconds of the wait and of the safety.
    void cool(teserra::f32 dt) noexcept {
        safe = std::max(0.0F, safe - dt);
        wait = std::max(0.0F, wait - dt);
    }

    /// Starts toward `direction`, of any length; false while waiting or without a direction.
    bool start(teserra::Vec2 direction) noexcept {
        const teserra::f32 length = teserra::math::length(direction);
        if (wait > 0.0F || length < 1.0e-4F) {
            return false;
        }
        way = direction / length;
        left = balance::kDashSeconds;
        safe = balance::kDashSafeSeconds;
        wait = balance::kDashWaitSeconds;
        return true;
    }

    /// How far the burst carries in the next `dt` seconds; the steps of one add up to kDashDistance.
    [[nodiscard]] teserra::Vec2 take(teserra::f32 dt) noexcept {
        const teserra::f32 used = std::min(left, dt);
        left -= used;
        return way * (balance::kDashDistance * (used / balance::kDashSeconds));
    }
};

} // namespace lantern
