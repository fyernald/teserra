#pragma once

// The island's omens (#498): every so often a ring of goblins closes in, a stampede crosses, or a treasure
// goblin flees with a hoard. Here their numbers and where they start and go, as plain functions tested on
// their own (omens_test.cpp); omens.cpp runs them.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace lantern {

enum class Omen : teserra::u8 {
    Ring,
    Stampede,
    Treasure
};
inline constexpr teserra::u32 kOmenCount = 3;

namespace balance {

/// The first omen and the time between them; a demo shows them far sooner.
inline constexpr teserra::f32 kOmenFirst = 75.0F;
inline constexpr teserra::f32 kOmenEvery = 80.0F;
inline constexpr teserra::f32 kDemoOmenFirst = 24.0F;
inline constexpr teserra::f32 kDemoOmenEvery = 22.0F;

/// The ring: this many goblins, one more a level up to as many again, this far out.
inline constexpr teserra::u32 kRingGoblins = 22;
inline constexpr teserra::f32 kRingRadius = 8.0F;

/// The stampede: this many, running this long and this much faster, from this far off.
inline constexpr teserra::u32 kStampedeGoblins = 28;
inline constexpr teserra::f32 kStampedeSeconds = 6.0F;
inline constexpr teserra::f32 kStampedeSpeed = 2.2F;
inline constexpr teserra::f32 kStampedeFrom = 13.0F;

/// The treasure goblin: how long it can be caught, how fast it runs, how tough it is next to a shade, how
/// often it drops a bag and the bags its hoard bursts into.
inline constexpr teserra::f32 kTreasureSeconds = 15.0F;
inline constexpr teserra::f32 kTreasureSpeed = 1.45F;
/// ...but never faster than this, however fast goblins have grown (#508): it is there to be caught.
inline constexpr teserra::f32 kTreasureTopSpeed = 0.93F * kSpeed;
inline constexpr teserra::f32 kTreasureToughness = 10.0F;
inline constexpr teserra::f32 kTreasureBagEvery = 0.9F;
inline constexpr teserra::u32 kTreasureBagXp = 3;
inline constexpr teserra::u32 kHoardBags = 18;
inline constexpr teserra::u32 kHoardXp = 4;

} // namespace balance

/// How fast a bolting goblin of speed `own` runs, `times` its own. A stampede is meant to rush past; the
/// treasure goblin stays slower than the bearer walks.
[[nodiscard]] constexpr teserra::f32 boltingSpeed(teserra::f32 own, teserra::f32 times, bool treasure) {
    const teserra::f32 speed = own * times;
    return treasure ? std::min(speed, balance::kTreasureTopSpeed) : speed;
}

/// The omen of turn `turn`: they take turns.
[[nodiscard]] constexpr Omen omenAt(teserra::u32 turn) {
    return static_cast<Omen>(turn % kOmenCount);
}

/// Place `index` of `count` on a ring around `center`, flattened as the view is wider than it is tall.
[[nodiscard]] inline teserra::Vec2 ringSpot(teserra::Vec2 center, teserra::u32 index, teserra::u32 count,
                                            teserra::f32 radius) {
    const teserra::f32 angle =
        6.2831853F * static_cast<teserra::f32>(index) / static_cast<teserra::f32>(count == 0 ? 1 : count);
    return center + teserra::Vec2{std::cos(angle) * radius, std::sin(angle) * radius * 0.75F};
}

/// Where runner `index` of a stampede toward `way` (a unit vector) starts: in ranks of seven, kStampedeFrom
/// behind `center` and back.
[[nodiscard]] inline teserra::Vec2 stampedeSpot(teserra::Vec2 center, teserra::Vec2 way, teserra::u32 index) {
    const teserra::Vec2 across{-way.y, way.x};
    const auto place = static_cast<teserra::f32>(index % 7);
    const teserra::u32 full = index / 7; // ranks before this one
    const auto rank = static_cast<teserra::f32>(full);
    return center - (way * (balance::kStampedeFrom + (rank * 1.2F))) +
           (across * (((place - 3.0F) * 1.3F) + (rank * 0.3F)));
}

/// The way a fleeing goblin at `from` takes: away from `bearer`, turned as little as it must to find ground
/// that `free(point)` allows a step and a half ahead.
template <typename Free>
[[nodiscard]] teserra::Vec2 fleeWay(teserra::Vec2 from, teserra::Vec2 bearer, Free&& free) {
    const teserra::Vec2 off = from - bearer;
    const teserra::f32 distance = std::hypot(off.x, off.y);
    const teserra::Vec2 away = distance > 0.001F ? off / distance : teserra::Vec2{1.0F, 0.0F};
    constexpr std::array<teserra::f32, 7> kTurns{0.0F, 0.8F, -0.8F, 1.6F, -1.6F, 2.4F, -2.4F};
    for (const teserra::f32 turn : kTurns) {
        const teserra::Vec2 way{(away.x * std::cos(turn)) - (away.y * std::sin(turn)),
                                (away.x * std::sin(turn)) + (away.y * std::cos(turn))};
        if (free(from + (way * 1.5F))) {
            return way;
        }
    }
    return away;
}

} // namespace lantern
