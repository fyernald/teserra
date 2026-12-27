#pragma once

// Lantern Rush's rules: components, the game state resource and the systems that play a round. Everything
// that touches other entities asks the collision grid (scene::queryRadius()) instead of reading collision
// events, so a bolt hits on the frame it arrives and enemies need no pairs of their own.

#include <teserra/teserra.hpp>

#include "arena.hpp"
#include "art.hpp"
#include "balance.hpp"
#include "dash.hpp"
#include "elite.hpp"
#include "entrance.hpp"
#include "evolve.hpp"
#include "gold.hpp"
#include "guard.hpp"
#include "hitstop.hpp"
#include "items.hpp"
#include "lens.hpp"
#include "offer.hpp"
#include "orbit.hpp"
#include "progress.hpp"
#include "relics.hpp"
#include "sound.hpp"
#include "spit.hpp"
#include "split.hpp"
#include "streak.hpp"
#include "swarm.hpp"
#include "trials.hpp"
#include "view.hpp"
#include "weather.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace lantern {

using teserra::f32;
using teserra::u32;
using teserra::Vec2;

/// Collision layers. Nothing has a mask: the game finds what it needs with queries, so the collision update
/// computes no pairs at all.
inline constexpr u32 kPlayerLayer = 1U << 0U;
inline constexpr u32 kEnemyLayer = 1U << 1U;
inline constexpr u32 kSparkLayer = 1U << 2U;
/// Chests and items to walk into.
inline constexpr u32 kItemLayer = 1U << 3U;

struct Player {};
/// The quad the fog is drawn on.
struct Fog {};

/// The goblins (art.hpp's enemy sheets are in this order).
enum class EnemyKind : teserra::u8 {
    Shade,    ///< the torch goblin
    Wisp,     ///< the TNT goblin: small, fast and fragile, joins early
    Brute,    ///< the barrel: large and tough, joins later
    Lord,     ///< the Goblin Chief, a boss that comes back on a timer
    Guard,    ///< a goblin that holds a shield toward the bearer (#517)
    Decoy,    ///< a false copy of the Goblin Chief: one hit and it is gone, and it hurts nobody (#516)
    Spitter,  ///< stops at a distance and spits slow blobs at the bearer (#441)
    Splitter, ///< bursts into small goblins when it falls (#441)
};

struct Enemy {
    EnemyKind kind = EnemyKind::Shade;
    f32 health = 10.0F;
    f32 maxHealth = 10.0F;
    f32 speed = 2.0F;
    /// The share of its speed cold leaves it.
    f32 pace = 1.0F;
    /// How it moves, eased so a crowd does not twitch.
    Vec2 velocity{};
    /// The color a status washes over it; none while its alpha is 0.
    teserra::Color wash{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    u32 xp = 1;
    /// Seconds until embers can burn it again.
    f32 burnCooldown = 0.0F;
    /// Seconds its white hit flash still shows, and the push of the last hit (units a second), decaying.
    f32 flash = 0.0F;
    Vec2 knock{};
    /// What its clip shows.
    Facing facing = Facing::Right;
    EnemyAction action = EnemyAction::Run;
    /// Whether it has its health bar (from its first hit).
    bool bar = false;
    /// Whether it makes a move of its own, so the crowd's walking leaves it alone (a chief, #492).
    bool held = false;
    /// Whether it is under the ground and nothing can hurt it (a chief burrowing, #514).
    bool buried = false;
    /// Arrows its shield can take yet (a shield goblin, #517), and whether the last hit was taken by it, for
    /// the arrow to read.
    u32 shield = 0;
    bool blocked = false;
    /// Seconds until a spitter spits again (#441).
    f32 spitIn = 0.0F;
    /// Whether it is an elite, which leaves a chest (#441).
    Elite elite = Elite::None;
    /// Which goblin of the round it is. Its entity is used again (pools.hpp), so what remembers a goblin for
    /// longer than a frame remembers this too.
    u32 serial = 0;
    /// Its shield and the two parts of its health bar, while it has them.
    teserra::ecs::Entity guardShield{};
    teserra::ecs::Entity barBack{};
    teserra::ecs::Entity barFill{};
};

/// The shield a shield goblin holds, a child of it that faces the bearer; gone when the shield is.
struct GuardShield {
    teserra::ecs::Entity owner{};
};

/// The music's own entity, whose pitch rises with the tension of a chief's fight (#512).
struct MusicTrack {};

/// The fill of a damaged enemy's health bar: a child of the enemy, scaled by its health.
struct EnemyBar {
    teserra::ecs::Entity owner{};
};

/// An item lying on the ground.
struct Pickup {
    Item item = Item::Meat;
};

/// A mine: ready, filling while the bearer holds its door, or resting.
struct Shrine {
    Vec2 door{};
    f32 charge = 0.0F;
    f32 rest = 0.0F;
};

/// A goblin running its own way (#498): a stampede straight across, or the treasure goblin fleeing.
struct Bolting {
    Vec2 way{};
    f32 left = 0.0F;
    f32 speed = 1.0F; ///< times its own
    bool treasure = false;
    f32 dropIn = 0.0F; ///< until its next bag
};

/// A rune stone (#494): where its circle is, how long the bearer has waited in it, and how long it stays dark
/// once used.
struct Rune {
    Vec2 spot{};
    f32 charge = 0.0F;
    f32 rest = 0.0F;
};

/// A chest; a boss's deals cards.
struct Chest {
    bool boss = false;
};

/// A one-shot effect (a skull, a blast) that is removed when its animation ends.
/// One of the arrows at the screen's edge toward what is out of view (#471).
struct Marker {
    teserra::u32 index = 0;
};

struct Remains {
    f32 seconds = 0.0F;
    /// Whether it is a felled goblin falling apart (shaders/crumble.frag), counted apart.
    bool husk = false;
};

/// A fire spirit circling the bearer; `index` places it on the circle.
struct Ember {
    u32 index = 0;
};

/// A shockwave expanding from where the bearer stood.
struct Pulse {
    f32 radius = 0.0F;
    f32 maxRadius = balance::pulseRadius(1);
    f32 damage = balance::pulseDamage(1);
};

/// An arrow, flying straight.
struct Bolt {
    Vec2 velocity{};
    f32 life = 1.2F;
    f32 damage = 10.0F;
    u32 pierce = 0;  ///< enemies it passes through before it fades
    u32 bounces = 0; ///< times it then turns for another one (ricochet)
    /// The last goblins it went through (Enemy::serial), so it hurts each once while it is inside them.
    std::array<u32, 4> struck{};
    u32 strikes = 0;

    [[nodiscard]] bool went(const Enemy& enemy) const noexcept {
        return std::ranges::find(struck, enemy.serial) != struck.end();
    }
    void remember(const Enemy& enemy) noexcept { struck[strikes++ % struck.size()] = enemy.serial; }
};

/// A copy of the bearer that fights along (#487); `side` is -1 on the left and 1 on the right.
struct Clone {
    teserra::f32 side = 1.0F;
};

/// A bag of gold (XP) an enemy dropped. It lies a while, trembles and is gone (gold.hpp); inside the pickup
/// radius it flies to the bearer instead, over anything.
struct Spark {
    u32 xp = 1;
    bool homing = false;
    /// Who draws it in when not the bearer: a ghost (#489).
    teserra::ecs::Entity to{};
    /// Seconds left of its squash once collected; negative while it is on the floor.
    f32 popping = -1.0F;
    /// Seconds it still lies, where, how far along its tremble it is and how long it has flown.
    f32 left = balance::kGoldSeconds;
    Vec2 rest{};
    f32 phase = 0.0F;
    f32 flight = 0.0F;
};

/// One of a small pool of emitters that puff dust where goblins fall (`index` in the pool); the Goblin
/// Chief's fall has its own (`lord`).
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
    Entrance, ///< a Goblin Chief has just come: the round stands still while the camera shows it (#511)
    Loading,  ///< the pools are being built, before the title (#506)
};

/// What a card screen offers.
enum class Deal : teserra::u8 {
    LevelUp,   ///< upgrades, at a level reached
    BossChest, ///< upgrades, rarer ones far more often
    Chest,     ///< items to choose from (#486)
    Rune,      ///< upgrades already held, one level more (#494)
    Relic,     ///< one for the round, as it starts (#499)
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
    /// Real seconds into a chief's entrance (#511), while the phase is Entrance.
    f32 entranceSeconds = 0.0F;
    /// Seconds until a broken shield is back (#518); 0 while it holds.
    f32 shieldWait = 0.0F;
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
    /// What might, heavy hits and leeching make of every hit, and the health waiting to come back.
    f32 might = 1.0F;
    f32 knockback = 1.0F;
    f32 leech = 0.0F;
    f32 healBank = 0.0F;
    /// The items that last, the next chest and what lies around.
    Buffs buffs{};
    f32 nextChestSeconds = balance::kFirstChestSeconds;
    u32 pickups = 0;
    /// Item screens the demo has had, so it shows the clones often.
    u32 demoChests = 0;
    /// An item chosen from a chest, applied once the round goes on.
    std::optional<Item> chosenItem{};
    /// The nearest chest or item, which the demo's bearer goes for.
    std::optional<Vec2> lootAt{};
    /// Kills one after another, and the frenzy a long run of them sets off (#500).
    Streak streak{};
    /// The relic taken as the round started and what it changes (#499); whether it is still to be offered,
    /// and whether its chest is still to be put down.
    std::optional<lantern::Relic> relic{};
    RelicEffects boons{};
    std::array<lantern::Relic, kRelicChoices> relicCards{};
    bool relicDue = true;
    bool relicChest = false;
    /// The island's omens (#498): how many have come, when the next does (negative: not yet set), the goblins
    /// running their own way, the treasure goblin, and the banner naming what comes.
    u32 omens = 0;
    f32 nextOmen = -1.0F;
    u32 bolting = 0;
    teserra::ecs::Entity treasure{};
    /// The island's trials (#519): the one that is on, its seconds left, how many have come, when the next
    /// does (negative: not yet set), seconds until the storm's next strike, the way the bearer walks, and the
    /// part of a gold bag the night has not yet paid out.
    std::optional<Trial> trial{};
    f32 trialLeft = 0.0F;
    u32 trials = 0;
    f32 nextTrial = -1.0F;
    f32 strikeIn = 0.0F;
    Vec2 walkWay{};
    f32 goldCarry = 0.0F;
    /// Where the demo's bearer runs after it.
    std::optional<Vec2> chaseGoal{};
    std::string_view banner{};
    f32 bannerLeft = 0.0F;
    /// Seconds until the next trail wall may be drawn (#496), and when the demo draws one.
    f32 wallWait = 0.0F;
    f32 wallDemoNext = 18.0F;
    /// The map kept up by the HUD's button (#495).
    bool mapPinned = false;
    /// The rune stone the demo walks to and waits by, and when it next does (#494).
    std::optional<Vec2> runeGoal{};
    f32 nextRuneVisit = 12.0F;
    /// The living Goblin Chief, if any, and when the next one comes.
    teserra::ecs::Entity lord{};
    f32 nextLordSeconds = balance::kFirstLordSeconds;
    /// Chiefs that have come this round.
    u32 lords = 0;
    /// Where goblins fell with the bomb card this frame, for their blasts (#488).
    std::array<Vec2, balance::kMaxBlasts> blasts{};
    u32 blastCount = 0;
    /// Where the Orbit card's orbs are this frame, which the blobs of the spitters are stopped by (#441).
    std::array<Vec2, balance::kMaxOrbs> orbs{};
    u32 orbCount = 0;
    u32 pulseLevel = 0;
    f32 pulseTimer = 0.0F;
    /// Which way the bearer looks and whether it walks: what its clip shows.
    Facing facing = Facing::Right;
    bool moving = false;
    /// The shot being shown: its seconds left, its clip (art.hpp's knightShoot) and a count, so each shot
    /// starts the clip again.
    f32 shootSeconds = 0.0F;
    u32 shot = 2;
    u32 shotSerial = 0;
    u32 shownShot = 0;
    // Timers and counters.
    f32 fireTimer = 0.0F;
    /// Seconds until the next sound may start.
    /// Sounds played, which takes their variants in turn, and the time to the bearer's next step.
    u32 soundCount = 0;
    f32 stepSeconds = 0.0F;
    /// The climb of gold gathered in a row.
    Climb goldClimb{};
    /// The bearer's dash, and how often it was used (the demo logs it).
    Dash dash{};
    u32 dashes = 0;
    /// The island's events (#472): a mine's door being held (the round runs hotter), where the nearest ready
    /// one is (the demo goes there), and what the demo logs.
    bool shrineCharging = false;
    std::optional<Vec2> shrineAt{};
    u32 barrelsBlown = 0;
    u32 blessings = 0;
    u32 sheepGifts = 0;
    /// The weather the chiefs bring (#465): whether a new chief just arrived, what came last and how many.
    Sky sky{};
    bool weatherDue = false;
    Weather lastWeather = Weather::Clear;
    u32 weathers = 0;
    f32 spawnBudget = 0.0F;
    u32 enemies = 0;
    /// Goblins that have come this round, which numbers them (Enemy::serial, from 1).
    u32 spawned = 0;
    /// Blobs in flight (#441).
    u32 spits = 0;
    u32 floating = 0;
    u32 remains = 0;
    u32 husks = 0;
    /// Bags of gold lying or flying.
    u32 gold = 0;
    /// Enemies seen standing in a wall, which never should happen (counted by --autoplay runs).
    u32 inWalls = 0;
    u32 seed = 0x2545F491U;
    /// The card screen on offer: what it deals, how many cards (offer.count) and which upgrades or items.
    Deal deal = Deal::LevelUp;
    /// The screen on offer has used its one reroll (#485).
    bool rerolled = false;
    Offer offer{};
    std::array<Item, kChestChoices> itemCards{};
    /// Real seconds the epic screen flash still fades, and whether the burst around the bearer is due.
    f32 flashSeconds = 0.0F;
    bool epicBurst = false;
    /// Which offer the cards show, so a new one is dealt.
    u32 offerSerial = 0;
    /// The epic card has just arrived: its sound, flash, burst and shake are due.
    bool epicReveal = false;
    /// Real seconds since an EPIC card arrived on the screen now shown, or negative (#491).
    f32 sinceArrival = -1.0F;
    /// Seconds since a chief's slam last landed, or negative, and whether a chief rages (#492).
    f32 sinceSlam = -1.0F;
    bool chiefRaging = false;
    /// The tension of a chief's fight (#512): 0 to 1, seconds since the heart last beat and until it beats
    /// next, and until the chief's next step.
    f32 tension = 0.0F;
    f32 sinceHeart = 99.0F;
    f32 heartIn = 0.0F;
    f32 chiefStepIn = 0.0F;
    /// The rings blasts push through the picture (lens.hpp).
    Ripples ripples{};
    /// Feedback asked for this frame, applied by lantern_feel: frozen seconds and camera trauma.
    f32 hitStopRequest = 0.0F;
    f32 shakeRequest = 0.0F;
    /// Which of those freezes happen (#507).
    HitStops hitStops{};
    /// What the player keeps between rounds, applied by restart() (#443): the cards still locked, the
    /// lantern's color, the rerolls a card screen has beyond its first, and the Vitality bought.
    std::array<bool, kUpgradeCount> lockedCards{};
    u32 lantern = 0;
    u32 extraRerolls = 0;
    /// Rerolls the screen on offer has left (#485), and Goblin Chiefs banished and goblins felled by each
    /// card this round, which the records count.
    u32 rerollsLeft = 1;
    u32 lordsBanished = 0;
    std::array<u32, kUpgradeCount> weaponKills{};
    /// The round has been counted in the player's progress, and what it gave (the game-over screen shows it).
    bool scored = false;
    RoundReport report{};
    /// The menus' settings, kept across rounds. The shop and the records are screens over the title.
    bool shopOpen = false;
    bool recordsOpen = false;
    bool settingsOpen = false;
    bool muted = false;
    /// The drifting fog, switched in the settings.
    bool fog = true;
    /// The window fills the screen (F11 or the settings); main applies it to the window.
    bool fullscreen = false;
    f32 musicVolume = 0.7F;
    f32 effectsVolume = 1.0F;
    /// Where goblins fell this frame, for the puffs (at most kMaxPuffs; the rest go without).
    std::array<Vec2, 64> puffs{};
    teserra::u32 puffCount = 0;
    /// Where the Goblin Chief fell this frame, if it did.
    bool lordFell = false;
    Vec2 lordFellAt{};
    /// A weather held for as long as the run lasts (--weather).
    Weather forcedWeather = Weather::Clear;
    /// Spawns this many enemies right away, then keeps the count there (--stress).
    u32 stressEnemies = 0;
    /// The bearer wanders on its own and cannot die (--autoplay).
    bool autoplay = false;
    /// A demo says once that a ghost has gathered (#489).
    bool ghostGathered = false;

    /// Which evolutions the cards have reached (#441).
    std::array<bool, kEvolutionCount> evolutions{};
    [[nodiscard]] bool has(Evolution evolution) const noexcept {
        return evolutions[static_cast<teserra::usize>(evolution)];
    }

    /// How often an upgrade was taken.
    [[nodiscard]] u32 taken(Upgrade upgrade) const noexcept {
        return upgradeLevels[static_cast<teserra::usize>(upgrade)];
    }
    /// XP needed for the next level.
    [[nodiscard]] u32 xpForNextLevel() const noexcept { return balance::xpForNextLevel(level); }
    /// A random number in [0, 1).
    f32 random() noexcept;
};

/// Builds the island, the player and the camera in `level`, and adds the rules' systems (hud.hpp builds the
/// screens). False if the island could not be built (logged). The game starts in RoundPhase::Loading: call
/// buildPools() every frame until it is over.
[[nodiscard]] bool buildArena(teserra::scene::Scene& level, const Art& art, teserra::u32 stressEnemies,
                              bool autoplay);

/// Builds the next of the pools behind the loading screen (pools.hpp), and goes on to the title, or in a demo
/// or a stress run to the round, once all are there.
void buildPools(teserra::ecs::World& world);

/// Applies card `index` (below GameState::offer.count) of the screen on offer and resumes the round.
void chooseCard(teserra::ecs::World& world, teserra::usize index);

/// Deals the cards of the screen on offer anew; once per screen.
void rerollCards(teserra::ecs::World& world);

/// The demo mode (--autoplay): the bearer cannot die, has every weapon and starts in a mid-game crowd.
void startAutoplay(teserra::ecs::World& world);

/// Clears the round's enemies, arrows and drops and starts again.
void restart(teserra::ecs::World& world);

/// Adds the systems of the spitters and their blobs (spit.cpp).
void addSpitters(teserra::scene::Scene& level);

/// Adds the orbs of the Orbit card (orbit.cpp) and the sparks of the Swarm card (swarm.cpp), and takes them
/// away when a round ends.
void addOrbit(teserra::scene::Scene& level, const Art& art);
void clearOrbit(teserra::ecs::World& world);
void addSwarm(teserra::scene::Scene& level);
void clearSwarm(teserra::ecs::World& world);

/// Removes the blobs in flight.
void clearSpits(teserra::ecs::World& world);
/// Puts what the player keeps (the `Progress` resource) into the round: unlocked cards, the lantern,
/// Vitality, rerolls and a head start. Nothing in a demo or a stress run, which have every card and no perks.
void applyProgress(teserra::ecs::World& world);

/// Counts the round in the `Progress` resource, once: its embers, records and milestones. The caller saves.
void scoreRound(teserra::ecs::World& world);

/// The air shimmers over it (post.cpp): how far around, in world units, and by how many pixels.
struct HeatSource {
    f32 reach = 0.8F;
    f32 push = 1.5F;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::HeatSource, "LanternHeatSource");
TESERRA_COMPONENT(lantern::Spit, "LanternSpit");
TESERRA_COMPONENT(lantern::Progress, "LanternProgress");
TESERRA_COMPONENT(lantern::Player, "LanternPlayer");
TESERRA_COMPONENT(lantern::Enemy, "LanternEnemy");
TESERRA_COMPONENT(lantern::Bolt, "LanternBolt");
TESERRA_COMPONENT(lantern::Clone, "LanternClone");
TESERRA_COMPONENT(lantern::Ember, "LanternEmber");
TESERRA_COMPONENT(lantern::Remains, "LanternRemains");
TESERRA_COMPONENT(lantern::Pickup, "LanternPickup");
TESERRA_COMPONENT(lantern::Chest, "LanternChest");
TESERRA_COMPONENT(lantern::Rune, "LanternRune");
TESERRA_COMPONENT(lantern::Shrine, "LanternShrine");
TESERRA_COMPONENT(lantern::Bolting, "LanternBolting");
TESERRA_COMPONENT(lantern::Fog, "LanternFog");
TESERRA_COMPONENT(lantern::Leaves, "LanternLeaves");
TESERRA_COMPONENT(lantern::Pulse, "LanternPulse");
TESERRA_COMPONENT(lantern::Spark, "LanternSpark");
TESERRA_COMPONENT(lantern::Floating, "LanternFloating");
TESERRA_COMPONENT(lantern::Puff, "LanternPuff");
TESERRA_COMPONENT(lantern::ScreenFlash, "LanternScreenFlash");
TESERRA_COMPONENT(lantern::EnemyBar, "LanternEnemyBar");
TESERRA_COMPONENT(lantern::MusicTrack, "LanternMusicTrack");
TESERRA_COMPONENT(lantern::GuardShield, "LanternGuardShield");
TESERRA_COMPONENT(lantern::GameState, "LanternGameState");
