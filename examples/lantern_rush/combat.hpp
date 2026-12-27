#pragma once

// What the rules' files share: how a goblin is hurt, what an arrow's hit leaves for the elements to work on,
// and the elements' and cards' systems (powers.cpp) that gameplay.cpp builds in.

#include <teserra/teserra.hpp>

#include "gameplay.hpp"
#include "pools.hpp"
#include "status.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace lantern {

/// The colors the elements share between arrows, goblins, numbers and sparks (linear).
inline const teserra::Color kVenomColor{.r = 0.25F, .g = 0.9F, .b = 0.15F, .a = 1.0F};
inline const teserra::Color kFrostColor{.r = 0.35F, .g = 0.7F, .b = 1.0F, .a = 1.0F};
inline const teserra::Color kBlazeColor{.r = 1.0F, .g = 0.35F, .b = 0.03F, .a = 1.0F};
inline const teserra::Color kStormColor{.r = 1.0F, .g = 0.9F, .b = 0.3F, .a = 1.0F};
inline const teserra::Color kNumberColor{.r = 1.0F, .g = 0.93F, .b = 0.55F, .a = 1.0F};

/// One hit on a goblin.
struct Blow {
    f32 damage = 0.0F;
    /// The way it pushes.
    Vec2 away{};
    /// A weapon's own hit flashes and pushes; a tick of poison, fire or the aura does neither.
    bool direct = true;
    teserra::Color number = kNumberColor;
    /// A bomb's blast, whose kills do not burst again.
    bool blast = false;
    /// An arrow, which a shield goblin's shield takes when it comes at it (#517).
    bool arrow = false;
    /// The card whose kill this counts for in the records (#443): Upgrade::Damage for the plain arrows. Hits
    /// that are no card's (a barrel's blast) have none.
    std::optional<Upgrade> source{};
};

/// Damages a goblin (raised by the bearer's might), shows the number and, at zero health, fells it and drops
/// its gold. Not for one that is down already.
void damageEnemy(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art,
                 teserra::ecs::Entity target, Enemy& enemy, const Blow& blow);

/// A chief's clone vanishes in a puff (#516): at a hit, when its move is over or its chief is gone.
void vanishDecoy(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art,
                 teserra::ecs::Entity decoy, Enemy& enemy, Vec2 where);

/// Takes health from the bearer, with the hurt's sound and shake; ends the round at none. Nothing while a
/// dash or the last hurt keeps them safe, nor in a demo or a stress run.
void hurtBearer(teserra::ecs::SystemContext& ctx, GameState& state, f32 damage);

/// Plays a clip once where it is, such as a blast, unless too many play already.
void spawnRemains(teserra::ecs::SystemContext& ctx, GameState& state, const Art::Clip& clip, Vec2 at,
                  f32 scale, teserra::i16 on);

/// Leaves a bag with `xp` lying at `at` (gold.cpp).
void dropGold(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 at, teserra::u32 xp);

/// Adds the system that draws the gold in, ages it and offers the level-ups it brings.
void addGold(teserra::scene::Scene& level);

/// Deals a card screen of `kind` and stops the round for it (deals.cpp).
void deal(teserra::ecs::SystemContext& ctx, GameState& state, Deal kind);

/// Takes one more level of `upgrade`.
void applyUpgrade(teserra::ecs::World& world, GameState& state, Upgrade upgrade);

/// Leaves an item lying at `at`, unless too many lie around already.
bool leaveItem(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art, Item item, Vec2 at);

/// Words that float up from `at`.
void announce(teserra::ecs::SystemContext& ctx, GameState& state, Vec2 at, std::string_view words);

/// Adds the island's barrels, mines and sheep from its map, and their system (events.cpp).
void addEvents(teserra::scene::Scene& level, const Art& art);

/// Stands every barrel up again and readies the mines.
void clearEvents(teserra::ecs::World& world);

/// Gives an entity a lantern's light that shines at night only (weather.cpp). With `fade` it loses that much
/// of its intensity a second. The entity's scale sizes the light with it.
void addNightLight(teserra::ecs::World& world, teserra::ecs::Entity entity, f32 radius, teserra::Color color,
                   f32 intensity);
void addNightLight(teserra::ecs::Commands& commands, teserra::ecs::Entity entity, f32 radius,
                   teserra::Color color, f32 intensity, f32 fade = 0.0F);

/// Takes off the light that addNightLight() gave `entity`, if it has one.
void removeNightLight(teserra::ecs::Commands& commands, teserra::ecs::Entity entity);

/// A pool of dark, `size` across, that follows `owner` at night (weather.cpp).
void addNightShade(teserra::ecs::Commands& commands, teserra::ecs::Entity owner, const Art& art, f32 size);

/// Adds the weather the chiefs bring: its lights, rain and gale, and their systems.
void addWeather(teserra::scene::Scene& level, const Art& art);
void clearWeather(teserra::ecs::World& world);

/// Plays a cue's next variant, `volume` times as loud as the cue says and at `pitch` times its own, within
/// sound.hpp's limits.
void playSound(teserra::ecs::SystemContext& ctx, GameState& state, const Art::Cue& cue, f32 volume = 1.0F,
               f32 pitch = 1.0F);

/// The goblins arrows hit this frame, for the elements (a world resource).
struct ArrowHits {
    struct Hit {
        teserra::ecs::Entity enemy{};
        f32 damage = 0.0F;
    };
    std::vector<Hit> struck;
};

/// What a fallen goblin may leave besides its gold: an item, or for a Goblin Chief a boss chest.
void dropLoot(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art, EnemyKind kind, Vec2 at);

/// Adds the rune stones (runes.cpp) and removes them.
void addRunes(teserra::scene::Scene& level);
void clearRunes(teserra::ecs::World& world);

/// Adds the trail wall (walls.cpp) and takes any that stands down.
void addWalls(teserra::scene::Scene& level, const Art& art);
void clearWalls(teserra::ecs::World& world);

/// Where the mouse points on the ground; nothing without a camera.
[[nodiscard]] std::optional<teserra::Vec2> cursorOnGround(teserra::ecs::SystemContext& ctx,
                                                          const GameState& state);

/// The most goblins the waves and the omens keep alive at once.
inline constexpr teserra::u32 kMaxEnemies = 2000;
/// The most floating numbers, one-shot effects, felled goblins falling apart and pieces of lightning.
inline constexpr teserra::u32 kMaxFloating = 48;
inline constexpr teserra::u32 kMaxRemains = 60;
inline constexpr teserra::u32 kMaxHusks = 40;
inline constexpr teserra::u32 kMaxZaps = 160;

/// A piece of a lightning bolt, gone in a moment.
struct Zap {
    f32 left = 0.12F;
};

/// A patch of the burning trail (#490).
struct FirePatch {
    f32 left = 0.0F;
};

/// A spark of the Swarm card in flight.
struct Swarmling {
    Vec2 velocity{};
    /// Seconds it still flies.
    f32 life = balance::kSwarmSeconds;
};

/// The island's omens (omens.cpp).
void addOmens(teserra::scene::Scene& level);
/// The tension of a chief's fight (tension.cpp, #512).
void addTension(teserra::scene::Scene& level);
/// The island's trials, a night and a storm (trials.cpp, #519).
void addTrials(teserra::scene::Scene& level);
void clearTrials(teserra::ecs::World& world);

/// Whether a goblin of `kind` may stand at `at`: free ground there, and a way to the bearer.
[[nodiscard]] bool canSpawnKind(const Island& island, teserra::Vec2 at, EnemyKind kind);
/// A goblin of `kind` at `at`, `toughness` times as hard to fell as its kind is now; an elite is bigger,
/// tinted and either quick or tough, and leaves a chest. The null entity when every pooled goblin is alive.
teserra::ecs::Entity spawnEnemy(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art,
                                teserra::Vec2 at, EnemyKind kind, teserra::f32 toughness = 1.0F,
                                Elite elite = Elite::None);
/// Takes a goblin off the island, with its shield and its health bar: back to the pools (pools.hpp), or
/// destroyed if it is a chief.
void removeEnemy(teserra::ecs::SystemContext& ctx, teserra::ecs::Entity entity, Enemy& enemy);
/// A chest on the ground at `at` (loot.cpp).
void spawnChest(teserra::ecs::SystemContext& ctx, const Art& art, teserra::Vec2 at, bool boss);

/// The relics (relics.cpp): the system that offers them, and what taking one changes.
void addRelics(teserra::scene::Scene& level);
void takeRelic(teserra::ecs::World& world, GameState& state, Relic relic);

/// Adds the system of chests and items.
void addLoot(teserra::scene::Scene& level);

/// Removes the chests and items lying around.
void clearLoot(teserra::ecs::World& world);

/// Asks for a puff of dust at `at`.
void puffAt(GameState& state, Vec2 at);

/// Adds who fights beside the bearer (allies.cpp) and removes them.
void addAllies(teserra::scene::Scene& level);
/// The post-processing the game drives (post.cpp).
void addPost(teserra::scene::Scene& level);
/// The Goblin Chief's moves (chief.cpp), and the removal of their marks and hazards.
void addChiefs(teserra::scene::Scene& level);
void clearChiefs(teserra::ecs::World& world);
/// The demo's promise that nothing ends a frame in a wall: asserted in Debug, counted for its report.
void checkGround(GameState& state, bool free);
void clearAllies(teserra::ecs::World& world);

/// Adds what the elements and cards need (their sparks, the aura's circle) and their systems.
void addPowers(teserra::scene::Scene& level, const Art& art);

/// Removes what they made during a round.
void clearPowers(teserra::ecs::World& world);

} // namespace lantern

TESERRA_COMPONENT(lantern::ArrowHits, "LanternArrowHits");
TESERRA_COMPONENT(lantern::Zap, "LanternZap");
TESERRA_COMPONENT(lantern::FirePatch, "LanternFirePatch");
TESERRA_COMPONENT(lantern::Swarmling, "LanternSwarmling");
TESERRA_COMPONENT(lantern::Poisoned, "LanternPoisoned");
TESERRA_COMPONENT(lantern::Burning, "LanternBurning");
TESERRA_COMPONENT(lantern::Chilled, "LanternChilled");
