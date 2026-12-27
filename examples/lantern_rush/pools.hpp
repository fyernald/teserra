#pragma once

// The entities that come and go in numbers (#506): goblins, gold, arrows and effects are made once, behind
// the loading screen, and switched on and off from then on (the engine's EntityPool), so that a crowded round
// does not pay for creating and destroying hundreds of them. pools.cpp builds them; whoever spawns one takes
// it here, sets every value it needs and takes off what its last life left on it.

#include <teserra/core/assert.hpp>
#include <teserra/ecs/entity_pool.hpp>
#include <teserra/teserra.hpp>

#include <array>
#include <memory>

namespace lantern {

/// What is pooled.
enum class Pooled : teserra::u8 {
    Goblin, ///< every kind but the Goblin Chief and its clones
    Shield, ///< a shield goblin's shield
    BarBack,
    BarFill, ///< the two parts of a health bar
    Gold,
    Arrow,
    Number, ///< floating numbers and words
    Remains,
    Husk,
    Zap,
    FirePatch,
    Blob, ///< a spitter's
    Swarmling,
    Ring, ///< a shockwave
    Count
};
inline constexpr teserra::usize kPooledKinds = static_cast<teserra::usize>(Pooled::Count);

/// How many entities each pool has.
using PoolSizes = std::array<teserra::usize, kPooledKinds>;

/// The sizes for a round, or for a stress run of `stressEnemies` goblins.
[[nodiscard]] PoolSizes poolSizes(teserra::u32 stressEnemies);

/// The pools (a world resource). Built one at a time with buildNext(), so that a loading screen can draw in
/// between; nothing may be taken before all are.
class Pools {
public:
    explicit Pools(const PoolSizes& sizes)
        : m_sizes(sizes) {}

    /// Builds the next pool in `world`; false when none was left to build.
    bool buildNext(teserra::ecs::World& world);
    /// The share of the entities that are made, from 0 to 1.
    [[nodiscard]] teserra::f32 progress() const noexcept;
    [[nodiscard]] bool ready() const noexcept { return m_built == kPooledKinds; }

    /// Whether every entity of `kind` is in use.
    [[nodiscard]] bool full(Pooled kind) const { return pool(kind).available() == 0; }
    [[nodiscard]] teserra::usize inUse(Pooled kind) const { return pool(kind).inUse(); }

    /// Takes an entity of `kind`, switched on when `commands` is applied. When all are in use, goblins, their
    /// shields and their bars give the null entity; of the rest, the one that was taken first comes again.
    [[nodiscard]] teserra::ecs::Entity take(teserra::ecs::Commands& commands, Pooled kind) {
        return pool(kind).acquire(commands);
    }
    /// Gives back an entity of `kind`, switched off when `commands` is applied.
    void give(teserra::ecs::Commands& commands, Pooled kind, teserra::ecs::Entity entity) {
        pool(kind).release(commands, entity);
    }
    /// Whether `entity` is one of the pool of `kind`.
    [[nodiscard]] bool owns(Pooled kind, teserra::ecs::Entity entity) const {
        return pool(kind).owns(entity);
    }

    /// How many entities with a pooled kind's own component are not its pool's, or are missing from it: 0, as
    /// a round makes and destroys none of them.
    [[nodiscard]] teserra::usize strays(teserra::ecs::World& world) const;

    /// Between rounds: gives `entity` back to the pool it is from, or destroys it if it is from none.
    void discard(teserra::ecs::World& world, teserra::ecs::Entity entity);

private:
    [[nodiscard]] teserra::ecs::EntityPool& pool(Pooled kind) const {
        const auto& pool = m_pools[static_cast<teserra::usize>(kind)];
        TESERRA_ASSERT(pool != nullptr, "a pool is used before the loading screen has built it");
        return *pool;
    }

    PoolSizes m_sizes;
    std::array<std::unique_ptr<teserra::ecs::EntityPool>, kPooledKinds> m_pools;
    teserra::usize m_built = 0;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Pools, "LanternPools");
