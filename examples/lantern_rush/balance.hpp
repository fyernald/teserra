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
    // The arrows' elements (#461).
    Venom,
    Frost,
    Blaze,
    Storm,
    // More ways to build (#462).
    Strike,
    Aura,
    Ricochet,
    Knockback,
    Leech,
    Might,
    // Round three's cards (#488-#490).
    Bomb,
    BurnTrail,
    Ghost,
    Shield, ///< a shield that takes a hit and comes back (#518)
    Orbit,  ///< shields that circle the bearer, hurt goblins and stop blobs (#441)
    Swarm,  ///< sparks that hunt the nearest goblins (#441)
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
    {.name = "EPIC", .weight = 5, .color = {.r = 1.0F, .g = 0.32F, .b = 0.08F, .a = 1.0F}},
}};

/// The most arrows of a shot and flames circling: more would only cost frame time, so further levels of those
/// add damage instead.
inline constexpr teserra::u32 kMaxArrows = 8;
inline constexpr teserra::u32 kMaxEmbers = 8;
/// The most goblins lightning jumps on to, bolts that fall at once, and bounces of an arrow.
inline constexpr teserra::u32 kMaxJumps = 8;
inline constexpr teserra::u32 kMaxStrikes = 10;
inline constexpr teserra::u32 kMaxBounces = 6;
/// The last level of the cards that made the bearer too strong (#521); the other cards have none (#463).
inline constexpr teserra::u32 kMultishotLevels = 4;
inline constexpr teserra::u32 kQuickDrawLevels = 7;
inline constexpr teserra::u32 kShockwaveLevels = 3;
inline constexpr teserra::u32 kRicochetLevels = 5;
inline constexpr teserra::u32 kGhostLevels = 10;
inline constexpr teserra::u32 kShieldLevels = 5;
inline constexpr teserra::u32 kOrbitLevels = 5;
inline constexpr teserra::u32 kSwarmLevels = 5;

struct UpgradeSpec {
    std::string_view text;
    Rarity rarity = Rarity::Common;
    /// What the card says past `fullLevels`, where a level does something else; empty if all are alike.
    std::string_view beyond{};
    teserra::u32 fullLevels = 0;
    /// The card's last level, after which it is not offered again; 0 if it has none.
    teserra::u32 maxLevel = 0;
};

/// In the order of Upgrade. Most have no last level (#463); the strongest cards do (#521).
inline constexpr std::array<UpgradeSpec, kUpgradeCount> kUpgrades{{
    {.text = "Sharp arrows: +25% damage", .beyond = "Sharp arrows: more damage", .fullLevels = 5},
    {.text = "Quick draw: shoot faster", .maxLevel = kQuickDrawLevels},
    {.text = "Multishot: +1 arrow", .rarity = Rarity::Epic, .maxLevel = kMultishotLevels},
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
     .maxLevel = kShockwaveLevels},
    {.text = "Venom arrows: poison that stacks", .rarity = Rarity::Rare},
    {.text = "Frost arrows: slow, then freeze", .rarity = Rarity::Rare},
    {.text = "Blaze arrows: fire that spreads", .rarity = Rarity::Rare},
    {.text = "Storm arrows: lightning jumps on",
     .rarity = Rarity::Rare,
     .beyond = "Storm arrows: stronger lightning",
     .fullLevels = kMaxJumps - 1},
    {.text = "Sky strike: bolts fall from above",
     .rarity = Rarity::Epic,
     .beyond = "Sky strike: heavier bolts",
     .fullLevels = kMaxStrikes},
    {.text = "Aura: a circle that sears what is near", .rarity = Rarity::Rare},
    {.text = "Ricochet: arrows bounce on", .rarity = Rarity::Rare, .maxLevel = kRicochetLevels},
    {.text = "Heavy hits: push goblins further"},
    {.text = "Leeching: heal from the damage you deal", .rarity = Rarity::Epic},
    {.text = "Might: +15% damage of every kind"},
    {.text = "Bomb: the fallen burst, hurting those near", .rarity = Rarity::Rare},
    {.text = "Burning steps: leave fire where you walk", .rarity = Rarity::Rare},
    {.text = "Ghost friend: gathers gold, haunts goblins",
     .rarity = Rarity::Epic,
     .beyond = "Ghost friend: reaches farther",
     .fullLevels = 4,
     .maxLevel = kGhostLevels},
    {.text = "Shield: blocks a hit, back after a while", .rarity = Rarity::Rare, .maxLevel = kShieldLevels},
    {.text = "Orbit: shields circle you and stop blobs", .rarity = Rarity::Rare, .maxLevel = kOrbitLevels},
    {.text = "Swarm: sparks hunt the nearest goblins", .rarity = Rarity::Rare, .maxLevel = kSwarmLevels},
}};

/// The text of the card that would bring `upgrade` to `level`: "name: what it does".
[[nodiscard]] constexpr std::string_view upgradeText(Upgrade upgrade, teserra::u32 level) {
    const UpgradeSpec& spec = kUpgrades[static_cast<teserra::usize>(upgrade)];
    return !spec.beyond.empty() && level > spec.fullLevels ? spec.beyond : spec.text;
}

/// Whether `level` of `upgrade` is its last (or past it), so that the card is not offered again (#521).
[[nodiscard]] constexpr bool atLastLevel(Upgrade upgrade, teserra::u32 level) {
    const teserra::u32 last = kUpgrades[static_cast<teserra::usize>(upgrade)].maxLevel;
    return last != 0 && level >= last;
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

// The dash (#471): this far in this long, safe a little past it, then the wait.
inline constexpr f32 kDashDistance = 3.0F;
inline constexpr f32 kDashSeconds = 0.15F;
inline constexpr f32 kDashSafeSeconds = 0.35F;
inline constexpr f32 kDashWaitSeconds = 3.0F;

// The island's own (#472). A barrel's blast hurts goblins and, a little, the bearer; it stands again later.
inline constexpr f32 kBarrelRadius = 2.2F;
inline constexpr f32 kBarrelSelfRadius = 1.4F;
inline constexpr f32 kBarrelSelfDamage = 15.0F;
inline constexpr f32 kBarrelSeconds = 45.0F;
/// What the blast takes of a goblin, growing with the round as goblins toughen.
[[nodiscard]] constexpr f32 barrelDamage(f32 seconds) {
    return 40.0F + (0.5F * seconds);
}
/// How long a mine's door must be held for its blessing, how long it rests after, and how much hotter the
/// round runs while it is held.
inline constexpr f32 kShrineSeconds = 4.0F;
inline constexpr f32 kShrineRestSeconds = 60.0F;
inline constexpr f32 kShrineHeat = 3.0F;
/// A sheep near the bearer leaves a meal this often at most.
inline constexpr f32 kSheepGiftSeconds = 30.0F;

// Bombs (#488): a goblin felled by anything but a bomb bursts, hurting those near; the blasts grow wider up
// to a limit and stronger without one. At most this many burst in a frame.
inline constexpr u32 kMaxBlasts = 8;
[[nodiscard]] constexpr f32 blastRadius(u32 level) {
    return std::min(1.0F + (0.15F * static_cast<f32>(level - 1)), 2.5F);
}
[[nodiscard]] constexpr f32 blastDamage(u32 level) {
    return 6.0F + (4.0F * static_cast<f32>(level));
}

// The burning trail (#490): fire where the bearer has walked. Each level makes it burn hotter (burnDamage),
// lie longer, so the trail is longer, and keep a goblin alight longer.
inline constexpr f32 kTrailStep = 0.5F;   ///< walked between one patch and the next
inline constexpr f32 kTrailReach = 0.45F; ///< how near a patch a goblin catches fire
inline constexpr u32 kMaxPatches = 80;
[[nodiscard]] constexpr f32 patchSeconds(u32 level) {
    return std::min(2.0F + (0.4F * static_cast<f32>(level - 1)), 5.0F);
}
[[nodiscard]] constexpr f32 trailBurnSeconds(u32 level) {
    return std::min(1.5F + (0.3F * static_cast<f32>(level - 1)), 4.0F);
}

// Ghosts (#489): one more a level up to a few, each gathering bags from farther and haunting harder.
inline constexpr u32 kMaxGhosts = 4;
[[nodiscard]] constexpr u32 ghosts(u32 level) {
    return std::min(level, kMaxGhosts);
}
[[nodiscard]] constexpr f32 ghostReach(u32 level) {
    return std::min(2.5F + (0.5F * static_cast<f32>(level - 1)), 8.0F);
}
[[nodiscard]] constexpr f32 ghostDamage(u32 level) {
    return 4.0F + (2.0F * static_cast<f32>(level));
}
/// How near a ghost haunts a goblin, how often, and how far from the bearer it strays.
inline constexpr f32 kHauntReach = 0.9F;
inline constexpr f32 kHauntSeconds = 0.6F;
inline constexpr f32 kGhostStray = 6.0F;
inline constexpr f32 kGhostSpeed = 3.8F;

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

// The arrows' elements (#461). A hit applies every element the bearer has; poison stacks, fire and cold only
// refresh.
inline constexpr f32 kPoisonSeconds = 4.0F;
inline constexpr f32 kPoisonTick = 0.5F;
inline constexpr u32 kPoisonStacks = 5;
/// What one stack takes each tick.
[[nodiscard]] constexpr f32 poisonDamage(u32 level) {
    return 0.5F + (0.5F * static_cast<f32>(level));
}
inline constexpr f32 kBurnSeconds = 2.0F;
inline constexpr f32 kBurnTick = 0.4F;
/// How often fire passes on: from a goblin an arrow lit, and from the one that goblin lit.
inline constexpr u32 kBurnSpreads = 2;
inline constexpr f32 kBurnSpreadRadius = 0.9F;
inline constexpr u32 kBurnSpreadTargets = 2;
[[nodiscard]] constexpr f32 burnDamage(u32 level) {
    return 1.0F + (1.5F * static_cast<f32>(level));
}
inline constexpr f32 kChillSeconds = 2.0F;
/// The share of its speed a chilled goblin keeps.
inline constexpr f32 kChillPace = 0.55F;
/// The hit of a chilled goblin that freezes it, and how long it cannot freeze again.
inline constexpr u32 kChillHits = 3;
inline constexpr f32 kThawImmunity = 2.0F;
/// 0.6 s at level 1, then closer to 2 s with every level.
[[nodiscard]] constexpr f32 freezeSeconds(u32 level) {
    return 0.6F * saturating(std::max(level, 1U) - 1, 0.25F, 7.0F / 3.0F);
}
inline constexpr f32 kJumpRange = 3.0F;
[[nodiscard]] constexpr u32 jumps(u32 level) {
    return level == 0 ? 0 : std::min(level + 1, kMaxJumps);
}
/// The share of the arrow's damage every jump deals.
[[nodiscard]] constexpr f32 jumpShare(u32 level) {
    return 0.4F + (0.1F * static_cast<f32>(std::max(level, 1U) - 1));
}

// Sky strike, aura, ricochet, heavy hits, leeching and might (#462).
[[nodiscard]] constexpr u32 strikes(u32 level) {
    return std::min(level, kMaxStrikes);
}
[[nodiscard]] constexpr f32 strikeDamage(u32 level) {
    return 10.0F + (10.0F * static_cast<f32>(level));
}
[[nodiscard]] constexpr f32 strikeInterval(u32 level) {
    return 1.5F + (3.0F * power(0.85F, std::max(level, 1U) - 1));
}
inline constexpr f32 kStrikeRange = 7.0F;
inline constexpr f32 kStrikeSplash = 0.8F;
[[nodiscard]] constexpr f32 auraRadius(u32 level) {
    return level == 0 ? 0.0F : 1.6F * saturating(level - 1, 0.15F, 1.5F);
}
inline constexpr f32 kAuraTick = 0.5F;
[[nodiscard]] constexpr f32 auraDamage(u32 level) {
    return 1.0F + (2.0F * static_cast<f32>(level));
}
[[nodiscard]] constexpr u32 bounces(u32 level) {
    return std::min(level, kMaxBounces);
}
inline constexpr f32 kBounceRange = 5.0F;
/// Seconds an arrow flies; ricochet makes it last.
inline constexpr f32 kArrowSeconds = 1.2F;
/// The first level adds 0.15 s, every further one brings the flight closer to 3 s.
[[nodiscard]] constexpr f32 arrowSeconds(u32 ricochet) {
    return kArrowSeconds * saturating(ricochet, 0.125F, 1.5F);
}
/// How far past the edge of the view an arrow may fly, in world units, before it is removed (#482): what is
/// shot beyond it is felled where nobody sees, and its gold lies where it is no use.
inline constexpr f32 kArrowViewMargin = 1.0F;
/// Whether an arrow `offsetX` and `offsetY` from the center of a view that is `halfWidth` and `halfHeight`
/// from its center to its edges is past the edge by more than kArrowViewMargin.
[[nodiscard]] constexpr bool arrowOutOfView(f32 offsetX, f32 offsetY, f32 halfWidth, f32 halfHeight) {
    const f32 reachX = halfWidth + kArrowViewMargin;
    const f32 reachY = halfHeight + kArrowViewMargin;
    return offsetX > reachX || offsetX < -reachX || offsetY > reachY || offsetY < -reachY;
}
[[nodiscard]] constexpr f32 knockbackFactor(u32 level) {
    return saturating(level, 0.4F, 2.5F);
}
/// The share of the damage dealt that heals, and the most it heals a second.
[[nodiscard]] constexpr f32 leechShare(u32 level) {
    return 0.08F * (1.0F - power(0.85F, level));
}
[[nodiscard]] constexpr f32 leechPerSecond(u32 level) {
    return level == 0 ? 0.0F : 2.0F + static_cast<f32>(level);
}
[[nodiscard]] constexpr f32 might(u32 level) {
    return 1.0F + (0.15F * static_cast<f32>(level));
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
/// From this time on, goblins grow tougher. Before it, one bolt takes a Shade.
inline constexpr f32 kToughnessFrom = 60.0F;
/// Past kToughnessFrom, health grows by this many base healths a minute, and by this many more for every
/// level the bearer has gained (#508).
inline constexpr f32 kHealthPerMinute = 1.5F;
inline constexpr f32 kHealthPerMinutePerLevel = 0.05F;
/// A goblin's health as a multiple of its base health: 1 until kToughnessFrom, and never less as time or the
/// bearer's level go up.
[[nodiscard]] constexpr f32 healthFactor(u32 level, f32 seconds) {
    const f32 minutes = std::max(0.0F, seconds - kToughnessFrom) / 60.0F;
    const f32 gained = static_cast<f32>(std::max(level, 1U) - 1U);
    return 1.0F + (minutes * (kHealthPerMinute + (kHealthPerMinutePerLevel * gained)));
}
/// The heat from which wisps (the TNT goblins) and brutes (the barrels) join.
inline constexpr f32 kWispsFromHeat = 2.5F;
inline constexpr f32 kBrutesFromHeat = 5.0F;
inline constexpr f32 kWispShare = 0.35F; ///< of the crowd once wisps come, brutes included
inline constexpr f32 kBruteShare = 0.14F;
inline constexpr f32 kFirstLordSeconds = 150.0F;
inline constexpr f32 kLordEverySeconds = 120.0F;
/// Whether a chief due at `dueSeconds` of the round is due at `seconds`: what spawns it, and what ends the
/// countdown of the HUD (#510).
[[nodiscard]] constexpr bool chiefIsDue(f32 seconds, f32 dueSeconds) {
    return seconds >= dueSeconds;
}
/// Seconds until the next chief is due; 0 once it is.
[[nodiscard]] constexpr f32 chiefDueIn(f32 seconds, f32 dueSeconds) {
    return chiefIsDue(seconds, dueSeconds) ? 0.0F : dueSeconds - seconds;
}
/// The whole seconds a countdown shows for `left`, rounded up so that it reads 1 until the chief is due.
[[nodiscard]] constexpr u32 countdownSeconds(f32 left) {
    if (left <= 0.0F) {
        return 0;
    }
    const auto whole = static_cast<u32>(left);
    return left > static_cast<f32>(whole) ? whole + 1 : whole;
}
/// A chief's health as a multiple of its base: one more base health a minute past kToughnessFrom. The
/// crowd's steeper curve (healthFactor) is not the chiefs'.
[[nodiscard]] constexpr f32 chiefHealthFactor(f32 seconds) {
    return 1.0F + (std::max(0.0F, seconds - kToughnessFrom) / 60.0F);
}
/// What the chief's health is multiplied by besides, by which chief of the round it is (1 and up): the first
/// ones are far weaker (#483), the fourth has all of its growth, and later ones more.
inline constexpr std::array<f32, 3> kEarlyLords{0.3F, 0.5F, 0.75F};
inline constexpr f32 kLaterLordGain = 0.4F;
[[nodiscard]] constexpr f32 lordStrength(u32 number) {
    if (number <= kEarlyLords.size()) {
        return kEarlyLords[number == 0 ? 0 : number - 1];
    }
    return 1.0F + (kLaterLordGain * static_cast<f32>(number - kEarlyLords.size() - 1));
}

/// The first two chiefs are left as #483 made them: the bearer's damage and the chief's hits do not touch
/// them.
inline constexpr u32 kGentleLords = 2;
/// Past them, a chief's health grows by this share of every base arrow's worth of damage the bearer has
/// gained
/// (#509): a bearer who hits harder meets a chief that holds out longer. `damage` is what one arrow does.
inline constexpr f32 kLordHealthPerDamage = 0.5F;
[[nodiscard]] constexpr f32 lordGrit(u32 number, f32 damage) {
    if (number <= kGentleLords) {
        return 1.0F;
    }
    return 1.0F + (kLordHealthPerDamage * std::max(0.0F, (damage / kBoltDamage) - 1.0F));
}
/// A chief's hits grow by this much of their base for every chief after the gentle ones, up to kLordHitMost
/// times it (#509).
inline constexpr f32 kLordHitGain = 0.25F;
inline constexpr f32 kLordHitMost = 3.0F;
/// What a hit of `damage` does when it is the hit of the chief `number` of the round.
[[nodiscard]] constexpr f32 chiefHit(f32 damage, u32 number) {
    const u32 later = number > kGentleLords ? number - kGentleLords : 0;
    return damage * std::min(kLordHitMost, 1.0F + (kLordHitGain * static_cast<f32>(later)));
}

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
inline constexpr EnemyStats kDecoy{.size = 3.0F, .health = 1.0F, .speed = 1.7F, .xp = 0};
inline constexpr EnemyStats kGuard{.size = 1.1F, .health = 24.0F, .speed = 2.2F, .xp = 2};
inline constexpr EnemyStats kSpitter{.size = 0.95F, .health = 8.0F, .speed = 2.2F, .xp = 2};
inline constexpr EnemyStats kSplitter{.size = 1.25F, .health = 20.0F, .speed = 1.9F, .xp = 3};

// Touching the crowd: a hit, plus a little per shade touching, then a moment of safety.
inline constexpr f32 kContactDamage = 7.0F;
inline constexpr f32 kContactDamagePerShade = 1.5F;
inline constexpr u32 kContactCrowd = 6; ///< shades beyond this many do not add damage
inline constexpr f32 kHurtCooldown = 0.6F;
/// Seconds a shield takes to come back after it blocked a hit: the first level's, and what each level after
/// it takes off (#518). Levels past the last are the last.
inline constexpr f32 kShieldRecharge = 22.0F;
inline constexpr f32 kShieldRechargeStep = 3.0F;
[[nodiscard]] constexpr f32 shieldRecharge(u32 level) {
    const u32 counted = std::clamp(level, 1U, kShieldLevels);
    return kShieldRecharge - (kShieldRechargeStep * static_cast<f32>(counted - 1));
}
/// The crowd hits harder by this share for every minute played.
inline constexpr f32 kContactGrowthPerMinute = 0.1F;
/// ...and by this much more for every level the bearer has gained (#508).
inline constexpr f32 kContactGrowthPerLevel = 0.02F;
[[nodiscard]] constexpr f32 contactDamage(u32 touching, f32 seconds, u32 level = 1) {
    const auto crowd = static_cast<f32>(std::min(touching, kContactCrowd));
    const f32 gained = static_cast<f32>(std::max(level, 1U) - 1U);
    return (kContactDamage + (kContactDamagePerShade * crowd)) *
           (1.0F + (kContactGrowthPerMinute * std::max(0.0F, seconds) / 60.0F) +
            (kContactGrowthPerLevel * gained));
}
/// Goblins run a little faster as time passes and the bearer levels, but never as fast as the bearer walks
/// (without boots or wind): the cap sits just under the base pace (#508).
inline constexpr f32 kSpeedGrowthPerMinute = 0.015F;
inline constexpr f32 kSpeedGrowthPerLevel = 0.005F;
inline constexpr f32 kEnemySpeedCap = 0.98F * kSpeed;
[[nodiscard]] constexpr f32 enemySpeed(f32 base, u32 level, f32 seconds) {
    const f32 gained = static_cast<f32>(std::max(level, 1U) - 1U);
    const f32 factor =
        1.0F + (kSpeedGrowthPerMinute * std::max(0.0F, seconds) / 60.0F) + (kSpeedGrowthPerLevel * gained);
    return std::min(base * factor, kEnemySpeedCap);
}

[[nodiscard]] constexpr u32 xpForNextLevel(u32 level) {
    // Cheap at first, while goblins are few; then faster than linearly, so a horde's gold does not race the
    // level away.
    return 3 + (level * 2) + ((level * level) / 4);
}

} // namespace balance
} // namespace lantern
