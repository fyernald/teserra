#pragma once

// What the rules' files share: how a goblin is hurt, what an arrow's hit leaves for the elements to work on,
// and the elements' and cards' systems (powers.cpp) that gameplay.cpp builds in.

#include <teserra/teserra.hpp>

#include "gameplay.hpp"
#include "status.hpp"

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
};

/// Damages a goblin (raised by the bearer's might), shows the number and, at zero health, fells it and drops
/// its gold. Not for one that is down already.
void damageEnemy(teserra::ecs::SystemContext& ctx, GameState& state, const Art& art,
                 teserra::ecs::Entity target, Enemy& enemy, const Blow& blow);

/// Plays a sound, at most one every 40 ms unless `always`.
void playSound(teserra::ecs::SystemContext& ctx, GameState& state,
               const teserra::assets::Asset<teserra::audio::AudioClip>& clip, f32 volume,
               bool always = false);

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

/// Adds the system of chests and items.
void addLoot(teserra::scene::Scene& level);

/// Removes the chests and items lying around.
void clearLoot(teserra::ecs::World& world);

/// Adds what the elements and cards need (their sparks, the aura's circle) and their systems.
void addPowers(teserra::scene::Scene& level, const Art& art);

/// Removes what they made during a round.
void clearPowers(teserra::ecs::World& world);

} // namespace lantern

TESERRA_COMPONENT(lantern::ArrowHits, "LanternArrowHits");
TESERRA_COMPONENT(lantern::Poisoned, "LanternPoisoned");
TESERRA_COMPONENT(lantern::Burning, "LanternBurning");
TESERRA_COMPONENT(lantern::Chilled, "LanternChilled");
