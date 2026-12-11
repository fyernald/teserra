#pragma once

// The Swarm card (#441): every few seconds the bearer lets loose sparks that hunt the nearest goblins. Only
// the rules are here, plain functions tested on their own (swarm_test.cpp); swarm.cpp flies the sparks.

#include <teserra/core/types.hpp>

#include "balance.hpp"
#include "evolve.hpp"

#include <algorithm>
#include <cmath>

namespace lantern {

namespace balance {

/// No more sparks than this fly at once (the card's last level, kSwarmLevels, is in balance.hpp).
inline constexpr teserra::u32 kMaxSwarm = 400;
/// A spark's speed (units a second), how quickly it turns toward its goblin (a share of the way a second),
/// how long it flies, how far it sees a goblin and how near it must pass to hit.
inline constexpr teserra::f32 kSwarmSpeed = 9.0F;
inline constexpr teserra::f32 kSwarmTurn = 7.0F;
inline constexpr teserra::f32 kSwarmSeconds = 3.0F;
inline constexpr teserra::f32 kSwarmSight = 8.0F;
inline constexpr teserra::f32 kSwarmReach = 0.45F;

/// Seconds between swarms: 4.5 at the first level, half a second less with each.
[[nodiscard]] constexpr teserra::f32 swarmInterval(teserra::u32 level) {
    const teserra::u32 counted = std::clamp(level, 1U, kSwarmLevels);
    return 4.5F - (0.5F * static_cast<teserra::f32>(counted - 1));
}

/// How many sparks a swarm has: three at the first level, one more with each, and more once the Hive has
/// evolved (#441).
[[nodiscard]] constexpr teserra::u32 swarmSize(teserra::u32 level, bool hive = false) {
    return level == 0 ? 0 : 2 + std::min(level, kSwarmLevels) + (hive ? kHiveSparks : 0U);
}

/// What one spark does.
[[nodiscard]] constexpr teserra::f32 swarmDamage(teserra::u32 level, bool hive = false) {
    return (4.0F + (2.0F * static_cast<teserra::f32>(level))) * (hive ? kHiveDamage : 1.0F);
}

} // namespace balance

struct SwarmVelocity {
    teserra::f32 x = 0.0F;
    teserra::f32 y = 0.0F;
};

/// A spark's velocity after `dt` seconds of turning toward a goblin that lies `(toX, toY)` from it: it keeps
/// its speed and bends toward the goblin. With nobody to seek, it flies on.
[[nodiscard]] inline SwarmVelocity homeIn(SwarmVelocity velocity, teserra::f32 toX, teserra::f32 toY,
                                          teserra::f32 dt) {
    const teserra::f32 away = std::sqrt((toX * toX) + (toY * toY));
    if (away < 1e-4F) {
        return velocity;
    }
    const teserra::f32 blend = std::min(1.0F, balance::kSwarmTurn * dt);
    const teserra::f32 wantX = toX / away * balance::kSwarmSpeed;
    const teserra::f32 wantY = toY / away * balance::kSwarmSpeed;
    SwarmVelocity bent{.x = velocity.x + ((wantX - velocity.x) * blend),
                       .y = velocity.y + ((wantY - velocity.y) * blend)};
    const teserra::f32 speed = std::sqrt((bent.x * bent.x) + (bent.y * bent.y));
    if (speed < 1e-4F) {
        return {.x = wantX, .y = wantY};
    }
    bent.x = bent.x / speed * balance::kSwarmSpeed;
    bent.y = bent.y / speed * balance::kSwarmSpeed;
    return bent;
}

} // namespace lantern
