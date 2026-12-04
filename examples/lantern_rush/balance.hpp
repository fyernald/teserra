#pragma once

// Lantern Rush's numbers in one place (#444): the upgrades and what their levels add up to, the weapons, the
// crowd and the bearer. A tuning pass edits this file, not the rules.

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

/// The most arrows of a shot and flames circling: more would only cost frame time, so further levels of those
/// add damage instead.
inline constexpr teserra::u32 kMaxArrows = 8;
inline constexpr teserra::u32 kMaxEmbers = 8;

struct UpgradeSpec {
    std::string_view text;
    Rarity rarity = Rarity::Common;
    /// What the card says past `fullLevels`, where a level does something else; empty if all are alike.
    std::string_view beyond{};
    teserra::u32 fullLevels = 0;
};

/// In the order of Upgrade. None has a last level (#463).
inline constexpr std::array<UpgradeSpec, kUpgradeCount> kUpgrades{{
    {.text = "Sharp arrows: +25% damage", .beyond = "Sharp arrows: more damage", .fullLevels = 5},
    {.text = "Quick draw: shoot faster"},
    {.text = "Multishot: +1 arrow",
     .rarity = Rarity::Epic,
     .beyond = "Multishot: +15% arrow damage",
     .fullLevels = kMaxArrows - 1},
    {.text = "Swift feet: move faster"},
    {.text = "Long reach: gather from farther"},
    {.text = "Piercing arrows: pass one more goblin", .rarity = Rarity::Rare},
    {.text = "Vigor: +20 max health, heal 40"},
    {.text = "Fire spirits: one more flame circling you",
     .rarity = Rarity::Rare,
     .beyond = "Fire spirits: hotter flames",
     .fullLevels = kMaxEmbers},
    {.text = "Shockwave: a ring of force, wider and sooner",
     .rarity = Rarity::Epic,
     .beyond = "Shockwave: a stronger blow",
     .fullLevels = 5},
}};

/// The text of the card that would bring `upgrade` to `level`: "name: what it does".
[[nodiscard]] constexpr std::string_view upgradeText(Upgrade upgrade, teserra::u32 level) {
    const UpgradeSpec& spec = kUpgrades[static_cast<teserra::usize>(upgrade)];
    return !spec.beyond.empty() && level > spec.fullLevels ? spec.beyond : spec.text;
}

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

// Embers: each burns a shade at most once per interval.
inline constexpr f32 kEmberDamage = 6.0F;
inline constexpr f32 kEmberDamagePerExtra = 1.0F;
inline constexpr f32 kEmberBurnInterval = 0.6F;

// What the levels of an upgrade add up to, from none taken. The first levels are as strong as they were with
// caps, later ones add less where more would break the game, and everything stays bounded or grows by sums.

[[nodiscard]] constexpr f32 power(f32 base, u32 exponent) {
    f32 result = 1.0F;
    for (u32 i = 0; i < exponent; ++i) {
        result *= base;
    }
    return result;
}

/// 1 with no level; the first adds `first`, each further one a share less, and all of them together `most`.
[[nodiscard]] constexpr f32 saturating(u32 level, f32 first, f32 most) {
    return 1.0F + (most * (1.0F - power(1.0F - (first / most), level)));
}

/// Damage compounds for this many levels; each one after adds as much as the last of them did.
inline constexpr u32 kCompoundingDamage = 5;
[[nodiscard]] constexpr f32 damageFactor(u32 level) {
    const u32 compounding = std::min(level, kCompoundingDamage);
    const f32 factor = power(kDamageStep, compounding);
    const f32 step = factor - (factor / kDamageStep);
    return factor + (step * static_cast<f32>(level - compounding));
}

/// What an arrow past kMaxArrows adds to all of them.
inline constexpr f32 kSpareArrowDamage = 0.15F;
[[nodiscard]] constexpr u32 arrows(u32 multishot) {
    return std::min(multishot + 1, kMaxArrows);
}
[[nodiscard]] constexpr f32 arrowDamage(u32 damage, u32 multishot) {
    const u32 spare = multishot - (arrows(multishot) - 1);
    return kBoltDamage * damageFactor(damage) * (1.0F + (kSpareArrowDamage * static_cast<f32>(spare)));
}

/// Seconds between shots: the first level takes kFireIntervalStep of the start, later ones approach the
/// floor.
inline constexpr f32 kFireIntervalFloor = 0.12F;
[[nodiscard]] constexpr f32 fireInterval(u32 level) {
    constexpr f32 kRange = kFireInterval - kFireIntervalFloor;
    constexpr f32 kKept = ((kFireInterval * kFireIntervalStep) - kFireIntervalFloor) / kRange;
    return kFireIntervalFloor + (kRange * power(kKept, level));
}

/// The most that speed and reach grow by, as a share of the start.
inline constexpr f32 kSpeedGain = 0.8F;
inline constexpr f32 kReachGain = 5.0F;
[[nodiscard]] constexpr f32 speed(u32 level) {
    return kSpeed * saturating(level, kSpeedStep - 1.0F, kSpeedGain);
}
[[nodiscard]] constexpr f32 pickupRadius(u32 level) {
    return kPickupRadius * saturating(level, kReachStep - 1.0F, kReachGain);
}

[[nodiscard]] constexpr f32 maxHealth(u32 vigor) {
    return kHealth + (kVigorHealth * static_cast<f32>(vigor));
}

[[nodiscard]] constexpr u32 embers(u32 level) {
    return std::min(level, kMaxEmbers);
}
/// Every level makes the flames hotter, the ones that add no flame too.
[[nodiscard]] constexpr f32 emberDamage(u32 level) {
    return kEmberDamage + (kEmberDamagePerExtra * static_cast<f32>(std::max(level, 1U) - 1));
}

// The light pulse, by level (1 and up). It never one-shots a Shade, which starts with 10 health.
[[nodiscard]] constexpr f32 pulseDamage(u32 level) {
    return 6.0F + (2.0F * static_cast<f32>(level - 1));
}
[[nodiscard]] constexpr f32 pulseInterval(u32 level) {
    return std::max(3.5F, 5.0F - (0.375F * static_cast<f32>(level - 1)));
}
[[nodiscard]] constexpr f32 pulseRadius(u32 level) {
    return std::min(6.0F, 3.5F + (0.5F * static_cast<f32>(level)));
}

// How hot the round is. A minute played is one step and six of the bearer's levels another, so the opening is
// calm whatever the bearer does and the horde comes later, sooner for one who grows fast.
inline constexpr f32 kSecondsPerHeat = 60.0F;
inline constexpr f32 kLevelsPerHeat = 6.0F;
[[nodiscard]] constexpr f32 heat(u32 level, f32 seconds) {
    return (std::max(0.0F, seconds) / kSecondsPerHeat) +
           (static_cast<f32>(std::max(level, 1U) - 1) / kLevelsPerHeat);
}
/// Enemies that arrive a second.
[[nodiscard]] constexpr f32 spawnsPerSecond(f32 hot) {
    return std::min(30.0F, 0.4F + (0.1F * hot) + (0.12F * hot * hot));
}
/// Enemies alive at once at most; no more arrive until some fall.
[[nodiscard]] constexpr u32 maxAlive(f32 hot) {
    return static_cast<u32>(std::min(600.0F, 8.0F + (4.0F * hot) + (2.5F * hot * hot)));
}
/// From this time on, health grows by one base health every kToughnessSeconds. Before it, one bolt takes a
/// Shade.
inline constexpr f32 kToughnessFrom = 60.0F;
inline constexpr f32 kToughnessSeconds = 60.0F;
/// The heat from which wisps (the TNT goblins) and brutes (the barrels) join.
inline constexpr f32 kWispsFromHeat = 2.5F;
inline constexpr f32 kBrutesFromHeat = 5.0F;
inline constexpr f32 kWispShare = 0.35F; ///< of the crowd once wisps come, brutes included
inline constexpr f32 kBruteShare = 0.14F;
inline constexpr f32 kFirstLordSeconds = 150.0F;
inline constexpr f32 kLordEverySeconds = 120.0F;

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
/// The crowd hits harder by this share for every minute played.
inline constexpr f32 kContactGrowthPerMinute = 0.1F;
[[nodiscard]] constexpr f32 contactDamage(u32 touching, f32 seconds) {
    const auto crowd = static_cast<f32>(std::min(touching, kContactCrowd));
    return (kContactDamage + (kContactDamagePerShade * crowd)) *
           (1.0F + (kContactGrowthPerMinute * std::max(0.0F, seconds) / 60.0F));
}

[[nodiscard]] constexpr u32 xpForNextLevel(u32 level) {
    // Cheap at first, while goblins are few; then faster than linearly, so a horde's gold does not race the
    // level away.
    return 3 + (level * 2) + ((level * level) / 4);
}

} // namespace balance
} // namespace lantern
