#pragma once

// Lantern Rush's numbers in one place (#444): the upgrades with their maximum levels, the weapons, the crowd
// and the bearer. A tuning pass edits this file, not the rules.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace lantern {

/// One of the choices of a level-up.
enum class Upgrade : teserra::u8 {
    Damage,
    FireRate,
    ExtraBolt,
    Speed,
    Reach,
    Pierce,
    Vigor,
    Embers,
    Pulse,
    Count,
};

inline constexpr teserra::usize kUpgradeCount = static_cast<teserra::usize>(Upgrade::Count);

/// How rare an upgrade's card is (#445): the stronger, the rarer.
enum class Rarity : teserra::u8 {
    Common,
    Rare,
    Epic
};

inline constexpr teserra::usize kRarityCount = 3;

struct RaritySpec {
    std::string_view name;
    /// The chance of this tier for one card, out of all the weights together.
    teserra::u32 weight = 1;
    /// The color of its cards and effects, linear.
    teserra::Color color{};
};

/// In the order of Rarity.
inline constexpr std::array<RaritySpec, kRarityCount> kRarities{{
    {.name = "Common", .weight = 75, .color = {.r = 0.85F, .g = 0.85F, .b = 0.85F, .a = 1.0F}},
    {.name = "Rare", .weight = 20, .color = {.r = 0.2F, .g = 0.55F, .b = 1.0F, .a = 1.0F}},
    {.name = "EPIC", .weight = 5, .color = {.r = 0.8F, .g = 0.25F, .b = 1.0F, .a = 1.0F}},
}};

struct UpgradeSpec {
    std::string_view text;
    /// Times it can be taken in a round; a maxed upgrade is no longer offered.
    teserra::u32 maxLevel = 1;
    Rarity rarity = Rarity::Common;
};

/// In the order of Upgrade.
inline constexpr std::array<UpgradeSpec, kUpgradeCount> kUpgrades{{
    {.text = "Sharp arrows: +25% damage", .maxLevel = 5},
    {.text = "Quick draw: shoot 15% faster", .maxLevel = 5},
    {.text = "Multishot: +1 arrow", .maxLevel = 3, .rarity = Rarity::Epic},
    {.text = "Swift feet: +8% speed", .maxLevel = 4},
    {.text = "Long reach: +30% pickup radius", .maxLevel = 4},
    {.text = "Piercing arrows: pass one more goblin", .maxLevel = 3, .rarity = Rarity::Rare},
    {.text = "Vigor: +20 max health, heal 40", .maxLevel = 5},
    {.text = "Fire spirits: one more flame circling you", .maxLevel = 4, .rarity = Rarity::Rare},
    {.text = "Shockwave: a ring of force, wider and sooner", .maxLevel = 5, .rarity = Rarity::Epic},
}};

namespace balance {

using teserra::f32;
using teserra::u32;

// The bearer and the bolts: what a round starts with, and what one level of an upgrade does.
inline constexpr f32 kHealth = 100.0F;
inline constexpr f32 kSpeed = 4.5F;
inline constexpr f32 kBoltDamage = 10.0F;
inline constexpr f32 kFireInterval = 0.6F;
inline constexpr f32 kPickupRadius = 2.5F;
inline constexpr f32 kDamageStep = 1.25F;
inline constexpr f32 kFireIntervalStep = 0.85F;
inline constexpr f32 kSpeedStep = 1.08F;
inline constexpr f32 kReachStep = 1.3F;
inline constexpr f32 kVigorHealth = 20.0F;
inline constexpr f32 kVigorHeal = 40.0F;
/// Healed at a level-up when every upgrade is maxed.
inline constexpr f32 kMaxedHeal = 25.0F;

// Embers: each burns a shade at most once per interval.
inline constexpr f32 kEmberDamage = 6.0F;
inline constexpr f32 kEmberDamagePerExtra = 1.0F;
inline constexpr f32 kEmberBurnInterval = 0.6F;

// The light pulse, by level (1 to its maximum). It never one-shots a Shade, which starts with 10 health.
[[nodiscard]] constexpr f32 pulseDamage(u32 level) {
    return 6.0F + (2.0F * static_cast<f32>(level - 1));
}
[[nodiscard]] constexpr f32 pulseInterval(u32 level) {
    return std::max(3.5F, 5.0F - (0.375F * static_cast<f32>(level - 1)));
}
[[nodiscard]] constexpr f32 pulseRadius(u32 level) {
    return std::min(6.0F, 3.5F + (0.5F * static_cast<f32>(level)));
}

// The crowd grows with the bearer's level, so it is thin at first and a horde only much later. Time sets a
// slow floor under that level, for a player who leaves the XP lying.
inline constexpr f32 kSecondsPerCrowdLevel = 40.0F;
[[nodiscard]] constexpr u32 crowdLevel(u32 level, f32 seconds) {
    return std::max(level, 1U + static_cast<u32>(std::max(0.0F, seconds) / kSecondsPerCrowdLevel));
}
/// Enemies that arrive a second.
[[nodiscard]] constexpr f32 spawnsPerSecond(u32 crowd) {
    const auto n = static_cast<f32>(std::max(crowd, 1U) - 1);
    return std::min(30.0F, 0.9F + (0.2F * n) + (0.025F * n * n));
}
/// Enemies alive at once at most; no more arrive until some fall.
[[nodiscard]] constexpr u32 maxAlive(u32 crowd) {
    const auto n = static_cast<f32>(std::max(crowd, 1U) - 1);
    return static_cast<u32>(std::min(600.0F, 18.0F + (7.0F * n) + (0.4F * n * n)));
}
/// From this time on, health grows by one base health every kToughnessSeconds. Before it, one bolt takes a
/// Shade.
inline constexpr f32 kToughnessFrom = 20.0F;
inline constexpr f32 kToughnessSeconds = 45.0F;
/// The crowd levels from which wisps (the TNT goblins) and brutes (the barrels) join.
inline constexpr u32 kWispsFromLevel = 4;
inline constexpr u32 kBrutesFromLevel = 7;
inline constexpr f32 kWispShare = 0.35F; ///< of the crowd once wisps come, brutes included
inline constexpr f32 kBruteShare = 0.14F;
inline constexpr f32 kFirstLordSeconds = 90.0F;
inline constexpr f32 kLordEverySeconds = 90.0F;

struct EnemyStats {
    f32 size;
    f32 health;
    f32 speed;
    u32 xp;
};

inline constexpr EnemyStats kShade{.size = 1.0F, .health = 10.0F, .speed = 2.5F, .xp = 1};
inline constexpr EnemyStats kWisp{.size = 0.8F, .health = 5.0F, .speed = 4.1F, .xp = 1};
inline constexpr EnemyStats kBrute{.size = 1.5F, .health = 45.0F, .speed = 1.8F, .xp = 5};
inline constexpr EnemyStats kLord{.size = 3.0F, .health = 1200.0F, .speed = 1.7F, .xp = 0};

// Touching the crowd: a hit, plus a little per shade touching, then a moment of safety.
inline constexpr f32 kContactDamage = 7.0F;
inline constexpr f32 kContactDamagePerShade = 1.5F;
inline constexpr u32 kContactCrowd = 6; ///< shades beyond this many do not add damage
inline constexpr f32 kHurtCooldown = 0.6F;

[[nodiscard]] constexpr u32 xpForNextLevel(u32 level) {
    // Grows faster than linearly, so a horde's gold does not race the level, and with it the horde, away.
    return 4 + (level * 3) + ((level * level) / 6);
}

} // namespace balance
} // namespace lantern
