#pragma once

// The island's trials (#519): at intervals a night or a storm changes how a stretch plays, with a price and a
// prize. Night: goblins hit harder and move faster, and leave more gold. Storm: lightning strikes ahead of
// the bearer, each marked on the ground first. Here the rules, as plain functions tested on their own
// (trials_test.cpp); trials.cpp runs them.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <cmath>
#include <optional>

namespace lantern {

enum class Trial : teserra::u8 {
    Night,
    Storm
};

namespace balance {

/// The first trial, the time between their starts and how long one lasts; a demo shows them far sooner.
inline constexpr teserra::f32 kTrialFirst = 100.0F;
inline constexpr teserra::f32 kTrialEvery = 150.0F;
inline constexpr teserra::f32 kTrialSeconds = 45.0F;
inline constexpr teserra::f32 kDemoTrialFirst = 14.0F;
inline constexpr teserra::f32 kDemoTrialEvery = 30.0F;
inline constexpr teserra::f32 kDemoTrialSeconds = 12.0F;

// Night: goblins hit this many times as hard, walk this many times as fast, and what falls is worth this many
// times as much.
inline constexpr teserra::f32 kNightHit = 1.1F;
inline constexpr teserra::f32 kNightPace = 1.1F;
inline constexpr teserra::f32 kNightGold = 1.5F;

// Storm: a strike every so often, marked this long before it can hurt (never under 0.6 s), this far ahead of
// the bearer's walk and scattered this far, hurting inside this radius.
inline constexpr teserra::f32 kStrikeEvery = 1.4F;
inline constexpr teserra::f32 kStrikeWarnSeconds = 0.8F;
inline constexpr teserra::f32 kStrikeAhead = 3.0F;
inline constexpr teserra::f32 kStrikeScatter = 1.6F;
inline constexpr teserra::f32 kStrikeRadius = 1.1F;
inline constexpr teserra::f32 kStrikeDamage = 16.0F;

} // namespace balance

/// The trial of turn `turn`: they take turns, the night first.
[[nodiscard]] constexpr Trial trialAt(teserra::u32 turn) {
    return turn % 2 == 0 ? Trial::Night : Trial::Storm;
}

/// Whether a trial begins now: the time has come (`seconds` of the round, `next` when it is due), none is on,
/// the sky is clear of a chief's weather and no chief lives.
[[nodiscard]] constexpr bool trialStarts(teserra::f32 seconds, teserra::f32 next, bool on, bool skyClear,
                                         bool chiefAlive) {
    return seconds >= next && !on && skyClear && !chiefAlive;
}

/// Whether a trial with `left` seconds to go goes on: until its time is up or a chief's weather comes.
[[nodiscard]] constexpr bool trialHolds(teserra::f32 left, bool skyClear, bool chiefAlive) {
    return left > 0.0F && skyClear && !chiefAlive;
}

/// How many times as hard goblins hit and how many times as fast they walk, under `trial` (none: 1).
[[nodiscard]] constexpr teserra::f32 trialHit(std::optional<Trial> trial) {
    return trial == Trial::Night ? balance::kNightHit : 1.0F;
}
[[nodiscard]] constexpr teserra::f32 trialPace(std::optional<Trial> trial) {
    return trial == Trial::Night ? balance::kNightPace : 1.0F;
}

/// The gold a bag of `xp` is worth under `trial`, whole numbers only: what the factor adds comes `carry` by
/// `carry`, so that a long run of single bags is worth as much more as the factor says, and no more.
[[nodiscard]] constexpr teserra::u32 trialGold(std::optional<Trial> trial, teserra::u32 xp,
                                               teserra::f32& carry) {
    if (trial != Trial::Night) {
        return xp;
    }
    carry += static_cast<teserra::f32>(xp) * (balance::kNightGold - 1.0F);
    const auto extra = static_cast<teserra::u32>(carry);
    carry -= static_cast<teserra::f32>(extra);
    return xp + extra;
}

/// Where the strike with the rolls `turn` and `far` (in [0, 1)) falls for a bearer at `bearer` walking along
/// `way` (zero when standing): ahead of the walk, scattered round that spot; round the bearer when standing.
[[nodiscard]] inline teserra::Vec2 strikeSpot(teserra::Vec2 bearer, teserra::Vec2 way, teserra::f32 turn,
                                              teserra::f32 far) {
    const teserra::f32 length = std::sqrt((way.x * way.x) + (way.y * way.y));
    const teserra::Vec2 ahead = length > 0.1F ? way * (balance::kStrikeAhead / length) : teserra::Vec2{};
    const teserra::f32 angle = turn * 6.2831853F;
    const teserra::f32 distance = balance::kStrikeScatter * std::sqrt(far);
    return bearer + ahead + (teserra::Vec2{std::cos(angle), std::sin(angle)} * distance);
}

} // namespace lantern
