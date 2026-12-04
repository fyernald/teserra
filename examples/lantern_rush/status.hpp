#pragma once

// What the elemental arrows leave on a goblin (#461), and the rules of each: poison stacks, fire only
// refreshes and passes on, cold slows and then freezes. Plain functions on plain components, tested on their
// own (status_test.cpp); powers.cpp runs them.

#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <algorithm>

namespace lantern {

struct Poisoned {
    teserra::f32 left = 0.0F;
    teserra::f32 untilTick = balance::kPoisonTick;
    teserra::u32 stacks = 0;
    teserra::u32 level = 1;
};

struct Burning {
    teserra::f32 left = 0.0F;
    teserra::f32 untilTick = balance::kBurnTick;
    teserra::u32 level = 1;
    /// How many more times this fire passes on.
    teserra::u32 spreads = 0;
};

struct Chilled {
    teserra::f32 left = 0.0F;
    teserra::u32 hits = 0;
    /// Seconds it still stands frozen, and then cannot freeze again.
    teserra::f32 frozen = 0.0F;
    teserra::f32 immune = 0.0F;
    teserra::u32 level = 1;
};

/// One more poisoned hit: a stack more, up to the most, and the time starts over.
inline void poison(Poisoned& status, teserra::u32 level) {
    status.stacks = std::min(status.stacks + 1, balance::kPoisonStacks);
    status.left = balance::kPoisonSeconds;
    status.level = std::max(status.level, level);
}

/// Fire does not stack: the stronger, longer and further spreading of the two stays.
inline void ignite(Burning& status, teserra::u32 level, teserra::u32 spreads, teserra::f32 seconds) {
    status.left = std::max(status.left, seconds);
    status.level = std::max(status.level, level);
    status.spreads = std::max(status.spreads, spreads);
}

/// One more cold hit: slowed anew, and every kChillHits of them freeze it, unless it just thawed.
inline void chill(Chilled& status, teserra::u32 level) {
    status.left = balance::kChillSeconds;
    status.level = std::max(status.level, level);
    if (status.frozen > 0.0F || status.immune > 0.0F) {
        return;
    }
    if (++status.hits >= balance::kChillHits) {
        status.hits = 0;
        status.frozen = balance::freezeSeconds(status.level);
    }
}

/// Passes `dt` seconds and returns the damage this step deals.
[[nodiscard]] inline teserra::f32 tick(Poisoned& status, teserra::f32 dt) {
    status.left -= dt;
    status.untilTick -= dt;
    if (status.untilTick > 0.0F) {
        return 0.0F;
    }
    status.untilTick += balance::kPoisonTick;
    return static_cast<teserra::f32>(status.stacks) * balance::poisonDamage(status.level);
}

[[nodiscard]] inline teserra::f32 tick(Burning& status, teserra::f32 dt) {
    status.left -= dt;
    status.untilTick -= dt;
    if (status.untilTick > 0.0F) {
        return 0.0F;
    }
    status.untilTick += balance::kBurnTick;
    return balance::burnDamage(status.level);
}

inline void tick(Chilled& status, teserra::f32 dt) {
    status.left -= dt;
    if (status.frozen > 0.0F) {
        status.frozen -= dt;
        if (status.frozen <= 0.0F) {
            status.immune = balance::kThawImmunity;
        }
    } else {
        status.immune = std::max(0.0F, status.immune - dt);
    }
}

[[nodiscard]] inline bool over(const Poisoned& status) {
    return status.left <= 0.0F;
}
[[nodiscard]] inline bool over(const Burning& status) {
    return status.left <= 0.0F;
}
/// Kept while it still counts against freezing again.
[[nodiscard]] inline bool over(const Chilled& status) {
    return status.left <= 0.0F && status.frozen <= 0.0F && status.immune <= 0.0F;
}

/// The share of its speed a goblin keeps: none while frozen.
[[nodiscard]] inline teserra::f32 pace(const Chilled& status) {
    if (status.frozen > 0.0F) {
        return 0.0F;
    }
    return status.left > 0.0F ? balance::kChillPace : 1.0F;
}

} // namespace lantern
