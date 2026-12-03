#pragma once

// Lantern Rush's rules: components, the game state resource and the systems that play a round. Everything
// that touches other entities asks the collision grid (scene::queryRadius()) instead of reading collision
// events, so a bolt hits on the frame it arrives and enemies need no pairs of their own.

#include <teserra/teserra.hpp>

#include "art.hpp"
#include "balance.hpp"
#include "offer.hpp"

#include <array>

namespace lantern {

using teserra::f32;
using teserra::u32;
using teserra::Vec2;

/// Collision layers. Nothing has a mask: the game finds what it needs with queries, so the collision update
/// computes no pairs at all.
inline constexpr u32 kPlayerLayer = 1U << 0U;
inline constexpr u32 kEnemyLayer = 1U << 1U;
inline constexpr u32 kSparkLayer = 1U << 2U;

struct Player {};

enum class EnemyKind : teserra::u8 {
    Shade,
    Wisp,  ///< small, fast and fragile, joins early
    Brute, ///< large and tough, joins later
    Lord,  ///< the Shade Lord, a boss that comes back on a timer
};

struct Enemy {
    EnemyKind kind = EnemyKind::Shade;
    f32 health = 10.0F;
    f32 maxHealth = 10.0F;
    f32 speed = 2.0F;
    u32 xp = 1;
    /// Seconds until embers can burn it again.
    f32 burnCooldown = 0.0F;
    /// Seconds its white hit flash still shows, and the push of the last hit (units a second), decaying.
    f32 flash = 0.0F;
    Vec2 knock{};
    /// Whether it has its health bar (from its first hit).
    bool bar = false;
};

/// The fill of a damaged enemy's health bar: a child of the enemy, scaled by its health.
struct EnemyBar {
    teserra::ecs::Entity owner{};
};

/// An ember circling the bearer; `index` places it on the circle.
struct Ember {
    u32 index = 0;
};

/// A ring of light expanding from where the bearer stood.
struct Pulse {
    f32 radius = 0.0F;
    f32 maxRadius = balance::pulseRadius(1);
    f32 damage = balance::pulseDamage(1);
};

/// A bolt of lantern light, flying straight.
struct Bolt {
    Vec2 velocity{};
    f32 life = 1.2F;
    f32 damage = 10.0F;
    u32 pierce = 0; ///< enemies it passes through before it fades
    teserra::ecs::Entity lastHit{};
};

/// An XP spark an enemy dropped; it flies to the player once inside the pickup radius.
struct Spark {
    u32 xp = 1;
    bool homing = false;
    /// Seconds left of its squash once collected; negative while it is on the floor.
    f32 popping = -1.0F;
};

/// One of a small pool of emitters that puff smoke where shades are banished (`index` in the pool); the Shade
/// Lord's fall has its own (`lord`).
struct Puff {
    teserra::u32 index = 0;
    bool lord = false;
    /// The burst around the bearer when an epic card is offered.
    bool epic = false;
};

/// The screen-wide flash of an epic reveal: a sprite on the camera, faded by GameState::flashSeconds.
struct ScreenFlash {};

/// A floating damage number.
struct Floating {
    f32 life = 0.6F;
};

enum class RoundPhase : teserra::u8 {
    Title,
    Playing,
    Paused,
    LevelUp,
    GameOver,
};

/// The round: the player's stats, progress and the level-up on offer (a world resource).
struct GameState {
    RoundPhase phase = RoundPhase::Playing;
    teserra::ecs::Entity player{};
    teserra::ecs::Entity camera{};
    f32 seconds = 0.0F;
    f32 health = balance::kHealth;
    f32 maxHealth = balance::kHealth;
    f32 hurtCooldown = 0.0F;
    u32 level = 1;
    u32 xp = 0;
    u32 kills = 0;
    /// The session's best round, kept across restarts.
    f32 bestSeconds = 0.0F;
    u32 bestKills = 0;
    // Stats the upgrades raise, and how often each was taken (indexed by Upgrade).
    std::array<u32, kUpgradeCount> upgradeLevels{};
    f32 speed = balance::kSpeed;
    f32 damage = balance::kBoltDamage;
    f32 fireInterval = balance::kFireInterval;
    u32 bolts = 1;
    u32 pierce = 0;
    f32 pickupRadius = balance::kPickupRadius;
    u32 embers = 0;
    f32 emberDamage = balance::kEmberDamage;
    f32 emberAngle = 0.0F;
    /// The living Shade Lord, if any, and when the next one comes.
    teserra::ecs::Entity lord{};
    f32 nextLordSeconds = balance::kFirstLordSeconds;
    u32 pulseLevel = 0;
    f32 pulseTimer = 0.0F;
    /// Which way the bearer looks and whether it walks: what its clip shows.
    Facing facing = Facing::Down;
    bool moving = false;
    // Timers and counters.
    f32 fireTimer = 0.0F;
    /// Seconds until the next sound may start.
    f32 soundTimer = 0.0F;
    f32 spawnBudget = 0.0F;
    u32 enemies = 0;
    u32 floating = 0;
    u32 seed = 0x2545F491U;
    /// The level-up on offer (fewer than three cards once upgrades are maxed).
    Offer offer{};
    /// Real seconds the epic screen flash still fades, and whether the burst around the bearer is due.
    f32 flashSeconds = 0.0F;
    bool epicBurst = false;
    /// Which offer the cards show, so a new one is dealt.
    u32 offerSerial = 0;
    /// The epic card has just arrived: its sound, flash, burst and shake are due.
    bool epicReveal = false;
    /// Feedback asked for this frame, applied by lantern_feel: frozen seconds and camera trauma.
    f32 hitStopRequest = 0.0F;
    f32 shakeRequest = 0.0F;
    /// The menus' settings, kept across rounds.
    bool settingsOpen = false;
    bool muted = false;
    f32 musicVolume = 0.7F;
    f32 effectsVolume = 1.0F;
    /// Where shades were banished this frame, for the puffs (at most kMaxPuffs; the rest go without).
    std::array<Vec2, 64> puffs{};
    teserra::u32 puffCount = 0;
    /// Where the Shade Lord fell this frame, if it did.
    bool lordFell = false;
    Vec2 lordFellAt{};
    /// Spawns this many enemies right away, then keeps the count there (--stress).
    u32 stressEnemies = 0;
    /// The bearer wanders on its own and cannot die (--autoplay).
    bool autoplay = false;

    /// XP needed for the next level.
    [[nodiscard]] u32 xpForNextLevel() const noexcept { return balance::xpForNextLevel(level); }
    /// A random number in [0, 1).
    f32 random() noexcept;
};

/// The half-size of the square arena, in world units.
inline constexpr f32 kArenaHalfSize = 32.0F;

/// Builds the arena, the player and the camera in `level`, and adds the rules' systems (hud.hpp builds the
/// screens).
void buildArena(teserra::scene::Scene& level, const Art& art, teserra::u32 stressEnemies, bool autoplay);

/// Applies card `index` (below GameState::offer.count) of the level-up on offer and resumes the round.
void chooseUpgrade(teserra::ecs::World& world, teserra::usize index);

/// The demo mode (--autoplay): the bearer cannot die and has every weapon from the start.
void startAutoplay(teserra::ecs::World& world);

/// Clears the round's enemies, bolts and sparks and starts again.
void restart(teserra::ecs::World& world);

} // namespace lantern

TESERRA_COMPONENT(lantern::Player, "LanternPlayer");
TESERRA_COMPONENT(lantern::Enemy, "LanternEnemy");
TESERRA_COMPONENT(lantern::Bolt, "LanternBolt");
TESERRA_COMPONENT(lantern::Ember, "LanternEmber");
TESERRA_COMPONENT(lantern::Pulse, "LanternPulse");
TESERRA_COMPONENT(lantern::Spark, "LanternSpark");
TESERRA_COMPONENT(lantern::Floating, "LanternFloating");
TESERRA_COMPONENT(lantern::Puff, "LanternPuff");
TESERRA_COMPONENT(lantern::ScreenFlash, "LanternScreenFlash");
TESERRA_COMPONENT(lantern::EnemyBar, "LanternEnemyBar");
TESERRA_COMPONENT(lantern::GameState, "LanternGameState");
