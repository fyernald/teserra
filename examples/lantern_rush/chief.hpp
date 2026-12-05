#pragma once

// What a Goblin Chief does besides walking (#492): it rests, warns, then charges or leaps and slams, and
// rages when hurt; and each weather's chief has an attack of its own (#493). Plain rules, tested on their own
// (chief_test.cpp); chief.cpp moves and draws it.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <cmath>

namespace lantern {

enum class ChiefMove : teserra::u8 {
    Walk, ///< none: it follows the bearer as goblins do
    Charge,
    Slam,      ///< a leap that slams the ground where the bearer stood
    Signature, ///< the attack of the weather it brought
    Burrow,    ///< sinks into the ground, follows the bearer unseen and bursts out where it stopped (#514)
};

enum class ChiefStage : teserra::u8 {
    Rest, ///< walking until its next move
    Warn, ///< standing still, showing what comes
    Act,
};

namespace balance {

/// How big the chief is drawn and how wide it stands.
inline constexpr teserra::f32 kChiefScale = 2.2F;
inline constexpr teserra::f32 kChiefWidth = 0.85F;
/// The demo's chiefs outlast every weapon long enough to show their moves.
inline constexpr teserra::f32 kDemoChiefToughness = 5.0F;

/// Seconds it walks before its first move, between moves, and between them in a rage.
inline constexpr teserra::f32 kChiefFirstRest = 2.0F;
inline constexpr teserra::f32 kChiefRest = 3.5F;
inline constexpr teserra::f32 kChiefRageRest = 2.0F;
/// How soon it looks again when no move reaches.
inline constexpr teserra::f32 kChiefLookAgain = 0.3F;
/// How near the bearer must be for a move at all.
inline constexpr teserra::f32 kChiefMoveReach = 13.0F;
/// The share of its health below which it rages, and how much faster it walks then.
inline constexpr teserra::f32 kChiefRageAt = 0.35F;
inline constexpr teserra::f32 kChiefRagePace = 1.35F;

// A charge: the warning, the rush, how near it runs the bearer down, and the room it needs.
inline constexpr teserra::f32 kChargeWarnSeconds = 0.7F;
inline constexpr teserra::f32 kChargeSeconds = 0.6F;
inline constexpr teserra::f32 kChargeSpeed = 11.0F;
inline constexpr teserra::f32 kChargeHit = 1.1F;
inline constexpr teserra::f32 kChargeDamage = 18.0F;
inline constexpr teserra::f32 kChargeFrom = 2.5F;
// A slam: the warning, the leap, how far and high, and what the landing hurts.
inline constexpr teserra::f32 kSlamWarnSeconds = 0.8F;
inline constexpr teserra::f32 kLeapSeconds = 0.45F;
inline constexpr teserra::f32 kLeapReach = 10.0F;
inline constexpr teserra::f32 kLeapHeight = 1.6F;
// Where a leap lands when its spot is blocked (#515): the nearest free ground, searched in rings round it.
inline constexpr teserra::f32 kLandingStep = 0.4F;
inline constexpr teserra::u32 kLandingRings = 8; ///< so it searches 3.2 around the spot
inline constexpr teserra::u32 kLandingAngles = 16;
// The burrow (#514): it sinks, follows the bearer under the ground, its spot locks a moment before it bursts
// out there (time to dodge, a dash does), and what is on the spot is hurt and thrown back.
inline constexpr teserra::f32 kBurrowSinkSeconds = 0.6F;
inline constexpr teserra::f32 kBurrowChaseSeconds = 2.6F;
inline constexpr teserra::f32 kBurrowLockSeconds = 0.8F; ///< never under half a second
inline constexpr teserra::f32 kBurrowSpeed = 6.5F;
inline constexpr teserra::f32 kBurrowFrom = 4.0F; ///< it only burrows when the bearer is at least this far
inline constexpr teserra::f32 kBurrowMarkFrom = 0.5F;
inline constexpr teserra::f32 kBurstRadius = 1.9F;
inline constexpr teserra::f32 kBurstDamage = 24.0F;
inline constexpr teserra::f32 kBurstKnock = 3.5F;
/// The first chief that burrows, and how many moves it makes between burrows: the later ones burrow more.
inline constexpr teserra::u32 kBurrowFromChief = 2;
inline constexpr teserra::u32 kMovesBetweenBurrows = 5;
inline constexpr teserra::u32 kMovesBetweenBurrowsLater = 4;
// The chief's clones (#516): on some of its charges and leaps, a few copies of it appear and make the same
// move, only to confuse. They do not hurt, one hit makes them vanish, and they go when the move is over.
inline constexpr teserra::u32 kCloneFromChief = 3;
inline constexpr teserra::u32 kCloneEvery = 3; ///< moves of the chief between the times it makes clones
inline constexpr teserra::u32 kCloneMost = 3;
inline constexpr teserra::f32 kCloneSeconds = 3.5F; ///< they never stay longer than this
inline constexpr teserra::f32 kCloneRing = 2.8F;    ///< how far from the chief they appear
// How many leaps in a row a chief makes before it goes on: one for the first two chiefs, then more (#515).
inline constexpr teserra::u32 kLeapsAfterTwo = 2;
inline constexpr teserra::u32 kLeapsAfterFive = 3;
inline constexpr teserra::f32 kSlamRadius = 2.2F;
inline constexpr teserra::f32 kSlamDamage = 22.0F;

// The weather's attack: the warning, and the moment the chief stands as it lets go.
inline constexpr teserra::f32 kSignatureWarnSeconds = 0.9F;
inline constexpr teserra::f32 kSignatureSeconds = 0.5F;
// Night: flames that crawl from it toward the bearer, leaving fire behind.
inline constexpr teserra::u32 kFlameTrails = 3;
inline constexpr teserra::f32 kFlameSpread = 0.45F; ///< radians between neighbors
inline constexpr teserra::f32 kFlameSpeed = 6.0F;
inline constexpr teserra::f32 kFlameSeconds = 2.0F;
inline constexpr teserra::f32 kFlameStep = 0.55F; ///< between the fires it leaves
inline constexpr teserra::f32 kEmberSeconds = 1.1F;
inline constexpr teserra::f32 kFlameRadius = 0.55F;
inline constexpr teserra::f32 kFlameDamage = 14.0F;
// Gale: lightning on marked spots, the first where the bearer stands.
inline constexpr teserra::u32 kLightningSpots = 5;
inline constexpr teserra::f32 kLightningDelay = 0.9F; ///< a spot is marked this long before it is struck
inline constexpr teserra::f32 kLightningStagger = 0.1F;
inline constexpr teserra::f32 kLightningScatter = 3.5F;
inline constexpr teserra::f32 kLightningRadius = 1.0F;
inline constexpr teserra::f32 kLightningDamage = 18.0F;
// Storm: rings of water that spread from it, to be dashed through.
inline constexpr teserra::u32 kWaves = 3;
inline constexpr teserra::f32 kWaveGap = 0.6F; ///< seconds between them
inline constexpr teserra::f32 kWaveFrom = 0.8F;
inline constexpr teserra::f32 kWaveSpeed = 5.0F;
inline constexpr teserra::f32 kWaveReach = 13.0F;
inline constexpr teserra::f32 kWaveHalf = 0.35F; ///< half the width that hurts
inline constexpr teserra::f32 kWaveDamage = 14.0F;

// A chief gets quicker (#513): its warnings and its rests keep a smaller share of their base times with each
// chief of the round after the first, and with rage; but a warning is never shorter than half a second, so
// every move stays fair (#492).
inline constexpr teserra::f32 kQuickenPerChief = 0.05F;
inline constexpr teserra::f32 kQuickenInRage = 0.1F;
inline constexpr teserra::f32 kQuickestShare = 0.6F; ///< of the base time, at the very most
inline constexpr teserra::f32 kLeastWarnSeconds = 0.5F;

} // namespace balance

struct ChiefMind {
    /// The move warned of or acted, kept until the next one.
    ChiefMove move = ChiefMove::Walk;
    ChiefStage stage = ChiefStage::Rest;
    /// Seconds left of the stage.
    teserra::f32 left = balance::kChiefFirstRest;
    bool raging = false;
    /// Which chief of the round it is (1 and up); the later ones are quicker.
    teserra::u32 number = 1;
    /// Leaps made in a row, until another move comes.
    teserra::u32 leaps = 0;
    /// Moves made since its last burrow, and all the moves it has made.
    teserra::u32 moves = 0;
    teserra::u32 made = 0;
};

/// What changed in a tick.
struct ChiefStep {
    bool warned = false;   ///< a move's warning began
    bool acted = false;    ///< the move itself began
    bool finished = false; ///< it is over: a slam lands now
    bool enraged = false;
};

/// The share of its base times that the chief `number` of the round keeps, raging or not.
[[nodiscard]] constexpr teserra::f32 quickness(teserra::u32 number, bool raging) {
    const teserra::f32 later = number > 1 ? static_cast<teserra::f32>(number - 1) : 0.0F;
    const teserra::f32 share =
        1.0F - (balance::kQuickenPerChief * later) - (raging ? balance::kQuickenInRage : 0.0F);
    return std::max(balance::kQuickestShare, share);
}

/// How long the chief `number` of the round warns of `move`, never under half a second.
[[nodiscard]] constexpr teserra::f32 warnSeconds(ChiefMove move, teserra::u32 number = 1,
                                                 bool raging = false) {
    teserra::f32 base = move == ChiefMove::Slam ? balance::kSlamWarnSeconds : balance::kChargeWarnSeconds;
    if (move == ChiefMove::Signature) {
        base = balance::kSignatureWarnSeconds;
    } else if (move == ChiefMove::Burrow) {
        base = balance::kBurrowSinkSeconds;
    }
    return std::max(balance::kLeastWarnSeconds, base * quickness(number, raging));
}

/// How long the chief `number` of the round walks between its moves.
[[nodiscard]] constexpr teserra::f32 restSeconds(teserra::u32 number, bool raging) {
    return (raging ? balance::kChiefRageRest : balance::kChiefRest) * quickness(number, false);
}

[[nodiscard]] constexpr teserra::f32 actSeconds(ChiefMove move) {
    if (move == ChiefMove::Signature) {
        return balance::kSignatureSeconds;
    }
    if (move == ChiefMove::Burrow) {
        return balance::kBurrowChaseSeconds + balance::kBurrowLockSeconds;
    }
    return move == ChiefMove::Slam ? balance::kLeapSeconds : balance::kChargeSeconds;
}

/// How many leaps in a row the chief `number` of the round makes: the first two make one, as before, and the
/// later ones come at the bearer by leaping more often.
[[nodiscard]] constexpr teserra::u32 leapsInARow(teserra::u32 number) {
    if (number <= 2) {
        return 1;
    }
    return number <= 5 ? balance::kLeapsAfterTwo : balance::kLeapsAfterFive;
}

/// The move of the chief `number` of the round, `distance` from the bearer, whose last one was `last` and who
/// has made `leaps` leaps in a row: it leaps as often as `leapsInARow` says, then charge, slam and, with a
/// weather's attack of its own (`signature`), that one take turns, but a charge needs room. A slam from
/// farther than it leaps goes as far as it can.
[[nodiscard]] constexpr ChiefMove nextMove(ChiefMove last, teserra::f32 distance, bool signature,
                                           teserra::u32 number, teserra::u32 leaps) {
    if (distance > balance::kChiefMoveReach) {
        return ChiefMove::Walk;
    }
    if (last == ChiefMove::Slam && leaps < leapsInARow(number)) {
        return ChiefMove::Slam;
    }
    if (last == ChiefMove::Slam && signature) {
        return ChiefMove::Signature;
    }
    const bool slam = last == ChiefMove::Charge || distance < balance::kChargeFrom;
    return slam ? ChiefMove::Slam : ChiefMove::Charge;
}

/// How many moves the chief `number` of the round makes between burrows.
[[nodiscard]] constexpr teserra::u32 movesBetweenBurrows(teserra::u32 number) {
    return number <= 4 ? balance::kMovesBetweenBurrows : balance::kMovesBetweenBurrowsLater;
}

/// Whether the chief `number` of the round, `distance` from the bearer and `moves` moves after its last
/// burrow, burrows now: not the first chief, and only with room to follow the bearer and the bearer within
/// its reach.
[[nodiscard]] constexpr bool burrowDue(teserra::u32 number, teserra::u32 moves, teserra::f32 distance) {
    return number >= balance::kBurrowFromChief && moves >= movesBetweenBurrows(number) &&
           distance >= balance::kBurrowFrom && distance <= balance::kChiefMoveReach;
}

/// Whether the spot of a burrow is locked with `left` seconds of the burrow to go: its last
/// kBurrowLockSeconds.
[[nodiscard]] constexpr bool burrowLocked(teserra::f32 left) {
    return left <= balance::kBurrowLockSeconds;
}

/// How far a burrowing chief at `from` goes toward the bearer at `bearer` in `dt` seconds: it follows at
/// kBurrowSpeed without overshooting, and stands still once its spot is locked.
[[nodiscard]] inline teserra::Vec2 burrowStep(teserra::Vec2 from, teserra::Vec2 bearer, teserra::f32 dt,
                                              bool locked) {
    const teserra::Vec2 way = bearer - from;
    const teserra::f32 distance = std::sqrt((way.x * way.x) + (way.y * way.y));
    if (locked || distance < 1.0e-4F) {
        return {};
    }
    return way * (std::min(distance, balance::kBurrowSpeed * dt) / distance);
}

/// The radius of the mark on the ground over a burrow with `left` seconds to go: it grows from
/// kBurrowMarkFrom to the burst's radius at the moment the spot locks, and stays there.
[[nodiscard]] constexpr teserra::f32 burrowMarkRadius(teserra::f32 left) {
    const teserra::f32 chase = balance::kBurrowChaseSeconds;
    const teserra::f32 along = std::clamp(1.0F - ((left - balance::kBurrowLockSeconds) / chase), 0.0F, 1.0F);
    return balance::kBurrowMarkFrom + ((balance::kBurstRadius - balance::kBurrowMarkFrom) * along);
}

/// Whether a bearer at `bearer` is under a burst at `spot`.
[[nodiscard]] inline bool burstHits(teserra::Vec2 spot, teserra::Vec2 bearer) {
    const teserra::Vec2 way = bearer - spot;
    return (way.x * way.x) + (way.y * way.y) < balance::kBurstRadius * balance::kBurstRadius;
}

/// How far a burst at `spot` throws a bearer at `bearer`: kBurstKnock, straight away from it (to the right if
/// they stand on the very spot).
[[nodiscard]] inline teserra::Vec2 burstKnock(teserra::Vec2 spot, teserra::Vec2 bearer) {
    const teserra::Vec2 way = bearer - spot;
    const teserra::f32 distance = std::sqrt((way.x * way.x) + (way.y * way.y));
    if (distance < 1.0e-4F) {
        return {balance::kBurstKnock, 0.0F};
    }
    return way * (balance::kBurstKnock / distance);
}

/// How many clones the chief `number` of the round makes, raging or not: none from the first two chiefs, one
/// from the third, two from the fifth, and one more in rage, never more than kCloneMost.
[[nodiscard]] constexpr teserra::u32 cloneCount(teserra::u32 number, bool raging) {
    if (number < balance::kCloneFromChief) {
        return 0;
    }
    const teserra::u32 base = number < 5 ? 1 : 2;
    return std::min(balance::kCloneMost, base + (raging ? 1U : 0U));
}

/// Whether the chief that has made `made` moves, this one included, makes clones with it: every third.
[[nodiscard]] constexpr bool cloneDue(teserra::u32 made) {
    return made > 0 && made % balance::kCloneEvery == 0;
}

/// Whether a clone of this age is gone, and whether a hit of `damage` makes one vanish (any does).
[[nodiscard]] constexpr bool cloneExpired(teserra::f32 age) {
    return age >= balance::kCloneSeconds;
}
[[nodiscard]] constexpr bool cloneVanishes(teserra::f32 damage) {
    return damage > 0.0F;
}

/// Where clone `index` of `count` appears round a chief at `center`: evenly round it, the first off to the
/// side so that none stands straight in line with the bearer's view.
[[nodiscard]] inline teserra::Vec2 cloneSpot(teserra::Vec2 center, teserra::u32 index, teserra::u32 count) {
    const teserra::f32 angle = 0.7F + (6.2831853F * static_cast<teserra::f32>(index) /
                                       static_cast<teserra::f32>(count == 0 ? 1 : count));
    return center + (teserra::Vec2{std::cos(angle), std::sin(angle) * 0.75F} * balance::kCloneRing);
}

/// Advances the mind of a chief `distance` from the bearer with `health` (0 to 1) of its life by `dt`;
/// `signature` says whether it has a weather's attack.
constexpr ChiefStep tickChief(ChiefMind& mind, teserra::f32 dt, teserra::f32 distance, teserra::f32 health,
                              bool signature) {
    ChiefStep step;
    if (!mind.raging && health > 0.0F && health < balance::kChiefRageAt) {
        mind.raging = true;
        step.enraged = true;
    }
    mind.left -= dt;
    if (mind.left > 0.0F) {
        return step;
    }
    switch (mind.stage) {
        case ChiefStage::Rest: {
            ChiefMove move = nextMove(mind.move, distance, signature, mind.number, mind.leaps);
            if (move != ChiefMove::Walk && burrowDue(mind.number, mind.moves, distance)) {
                move = ChiefMove::Burrow;
            }
            if (move == ChiefMove::Walk) {
                mind.left = balance::kChiefLookAgain;
                break;
            }
            mind.leaps = move == ChiefMove::Slam ? mind.leaps + 1 : 0;
            mind.moves = move == ChiefMove::Burrow ? 0 : mind.moves + 1;
            ++mind.made;
            mind.move = move;
            mind.stage = ChiefStage::Warn;
            mind.left = warnSeconds(move, mind.number, mind.raging);
            step.warned = true;
            break;
        }
        case ChiefStage::Warn:
            mind.stage = ChiefStage::Act;
            mind.left = actSeconds(mind.move);
            step.acted = true;
            break;
        case ChiefStage::Act:
            mind.stage = ChiefStage::Rest;
            mind.left = restSeconds(mind.number, mind.raging);
            step.finished = true;
            break;
    }
    return step;
}

/// The way the flame trail `index` of kFlameTrails goes, of a volley aimed along the unit vector `aim`: the
/// middle one at the bearer, the others to its sides.
[[nodiscard]] inline teserra::Vec2 flameWay(teserra::Vec2 aim, teserra::u32 index) {
    const teserra::f32 turn =
        (static_cast<teserra::f32>(index) - (static_cast<teserra::f32>(balance::kFlameTrails - 1) / 2.0F)) *
        balance::kFlameSpread;
    const teserra::f32 c = std::cos(turn);
    const teserra::f32 s = std::sin(turn);
    return {(aim.x * c) - (aim.y * s), (aim.x * s) + (aim.y * c)};
}

/// Where lightning spot `index` falls for a bearer at `bearer`: the first on them, the others scattered by
/// two rolls in [0, 1).
[[nodiscard]] inline teserra::Vec2 boltSpot(teserra::Vec2 bearer, teserra::u32 index, teserra::f32 turn,
                                            teserra::f32 far) {
    if (index == 0) {
        return bearer;
    }
    const teserra::f32 angle = turn * 6.2831853F;
    const teserra::f32 distance = balance::kLightningScatter * std::sqrt(far);
    return bearer + (teserra::Vec2{std::cos(angle), std::sin(angle)} * distance);
}

/// A wave's radius `age` seconds after it left; it has not left while negative.
[[nodiscard]] constexpr teserra::f32 waveRadius(teserra::f32 age) {
    return balance::kWaveFrom + (balance::kWaveSpeed * age);
}

/// Whether a wave of `radius` catches someone `distance` from its middle.
[[nodiscard]] constexpr bool waveCatches(teserra::f32 radius, teserra::f32 distance) {
    return distance > radius - balance::kWaveHalf && distance < radius + balance::kWaveHalf;
}

/// How far along its way (0 to 1) a leap is with `left` seconds of it to go.
[[nodiscard]] constexpr teserra::f32 leapAlong(teserra::f32 left) {
    return std::clamp(1.0F - (left / balance::kLeapSeconds), 0.0F, 1.0F);
}

/// Where a leap from `from` toward `target` lands: the target, or the point of its way `reach` from `from` if
/// that is nearer, and if that is not free ground (`free` says), the nearest free ground round it, the one
/// nearest `target` among those as near; `from` itself if there is none. It can go over whatever lies between
/// (walls, trees, props, the bearer's trail wall), for it only asks about where it comes down.
template <class Free>
[[nodiscard]] teserra::Vec2 landingSpot(teserra::Vec2 from, teserra::Vec2 target, teserra::f32 reach,
                                        Free&& free) {
    const teserra::Vec2 way = target - from;
    const teserra::f32 far = std::sqrt((way.x * way.x) + (way.y * way.y));
    const teserra::Vec2 wanted = far > reach && far > 0.0F ? from + (way * (reach / far)) : target;
    if (free(wanted)) {
        return wanted;
    }
    for (teserra::u32 ring = 1; ring <= balance::kLandingRings; ++ring) {
        const teserra::f32 radius = balance::kLandingStep * static_cast<teserra::f32>(ring);
        bool found = false;
        teserra::Vec2 best = from;
        teserra::f32 bestDistance = 0.0F;
        for (teserra::u32 i = 0; i < balance::kLandingAngles; ++i) {
            const teserra::f32 angle = 6.2831853F * static_cast<teserra::f32>(i) /
                                       static_cast<teserra::f32>(balance::kLandingAngles);
            const teserra::Vec2 spot = wanted + (teserra::Vec2{std::cos(angle), std::sin(angle)} * radius);
            const teserra::f32 dx = spot.x - target.x;
            const teserra::f32 dy = spot.y - target.y;
            const teserra::f32 distance = (dx * dx) + (dy * dy);
            if (free(spot) && (!found || distance < bestDistance)) {
                found = true;
                best = spot;
                bestDistance = distance;
            }
        }
        if (found) {
            return best;
        }
    }
    return from;
}

/// How high a leap is at `along` (0 to 1) of its way.
[[nodiscard]] constexpr teserra::f32 leapHeight(teserra::f32 along) {
    return along <= 0.0F || along >= 1.0F ? 0.0F : 4.0F * balance::kLeapHeight * along * (1.0F - along);
}

} // namespace lantern
