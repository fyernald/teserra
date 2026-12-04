#pragma once

// What a Goblin Chief does besides walking (#492): it rests, warns, then charges or leaps and slams, and
// rages when hurt. Plain rules, tested on their own (chief_test.cpp); chief.cpp moves and draws it.

#include <teserra/core/types.hpp>

namespace lantern {

enum class ChiefMove : teserra::u8 {
    Walk, ///< none: it follows the bearer as goblins do
    Charge,
    Slam, ///< a leap that slams the ground where the bearer stood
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
inline constexpr teserra::f32 kSlamRadius = 2.2F;
inline constexpr teserra::f32 kSlamDamage = 22.0F;

} // namespace balance

struct ChiefMind {
    /// The move warned of or acted, kept until the next one.
    ChiefMove move = ChiefMove::Walk;
    ChiefStage stage = ChiefStage::Rest;
    /// Seconds left of the stage.
    teserra::f32 left = balance::kChiefFirstRest;
    bool raging = false;
};

/// What changed in a tick.
struct ChiefStep {
    bool warned = false;   ///< a move's warning began
    bool acted = false;    ///< the move itself began
    bool finished = false; ///< it is over: a slam lands now
    bool enraged = false;
};

[[nodiscard]] constexpr teserra::f32 warnSeconds(ChiefMove move) {
    return move == ChiefMove::Slam ? balance::kSlamWarnSeconds : balance::kChargeWarnSeconds;
}

[[nodiscard]] constexpr teserra::f32 actSeconds(ChiefMove move) {
    return move == ChiefMove::Slam ? balance::kLeapSeconds : balance::kChargeSeconds;
}

/// The move of a chief `distance` from the bearer whose last one was `last`: charge and slam take turns,
/// but a charge needs room. A slam from farther than it leaps goes as far as it can.
[[nodiscard]] constexpr ChiefMove nextMove(ChiefMove last, teserra::f32 distance) {
    if (distance > balance::kChiefMoveReach) {
        return ChiefMove::Walk;
    }
    const bool slam = last == ChiefMove::Charge || distance < balance::kChargeFrom;
    return slam ? ChiefMove::Slam : ChiefMove::Charge;
}

/// Advances the mind of a chief `distance` from the bearer with `health` (0 to 1) of its life by `dt`.
constexpr ChiefStep tickChief(ChiefMind& mind, teserra::f32 dt, teserra::f32 distance, teserra::f32 health) {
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
            const ChiefMove move = nextMove(mind.move, distance);
            if (move == ChiefMove::Walk) {
                mind.left = balance::kChiefLookAgain;
                break;
            }
            mind.move = move;
            mind.stage = ChiefStage::Warn;
            mind.left = warnSeconds(move);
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
            mind.left = mind.raging ? balance::kChiefRageRest : balance::kChiefRest;
            step.finished = true;
            break;
    }
    return step;
}

/// How high a leap is at `along` (0 to 1) of its way.
[[nodiscard]] constexpr teserra::f32 leapHeight(teserra::f32 along) {
    return along <= 0.0F || along >= 1.0F ? 0.0F : 4.0F * balance::kLeapHeight * along * (1.0F - along);
}

} // namespace lantern
