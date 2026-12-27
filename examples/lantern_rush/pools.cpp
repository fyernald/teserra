#include "pools.hpp"

#include <teserra/ecs/disabled.hpp>

#include "combat.hpp"

#include <algorithm>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::usize;

namespace {

/// Goblins past the most that the waves keep alive: the pieces of splitters.
constexpr usize kSpareGoblins = 64;
/// Shield goblins and damaged barrel goblins are a small part of the crowd.
constexpr usize kShields = 512;
constexpr usize kBars = 512;
/// A volley of every card, with the clones', keeps fewer than this in the air.
constexpr usize kArrows = 512;
/// Words come on top of the numbers, which have a limit of their own.
constexpr usize kSpareWords = 16;
/// The blobs of a round's spitters; a stress run has far more of them.
constexpr usize kBlobs = 512;
constexpr usize kRings = 32;

// Gives a new pooled entity its components. Their values are set when it is taken; here they only have their
// place, so that taking it adds nothing.
void build(ecs::World& world, ecs::Entity entity, Pooled kind) {
    world.add<scene::Transform>(entity);
    world.add<scene::GlobalTransform>(entity);
    if (kind == Pooled::Number) {
        world.add<scene::Text>(entity);
    } else {
        world.add<scene::SpriteRenderer>(entity);
    }
    const auto light = [&] { addNightLight(world, entity, 1.0F, {}, 0.0F); };
    switch (kind) {
        case Pooled::Goblin:
            world.add<scene::Collider>(entity);
            world.add<scene::SpriteAnimation>(entity);
            world.add<Enemy>(entity);
            break;
        case Pooled::Shield:
            world.add<scene::Parent>(entity);
            world.add<GuardShield>(entity);
            break;
        case Pooled::BarBack:
            world.add<scene::Parent>(entity);
            break;
        case Pooled::BarFill:
            world.add<scene::Parent>(entity);
            world.add<EnemyBar>(entity);
            break;
        case Pooled::Gold:
            world.add<scene::Collider>(entity);
            world.add<Spark>(entity);
            light();
            break;
        case Pooled::Arrow:
            world.add<Bolt>(entity);
            light();
            break;
        case Pooled::Number:
            world.add<scene::Tween>(entity);
            world.add<Floating>(entity);
            break;
        case Pooled::Remains:
        case Pooled::Husk:
            world.add<scene::SpriteAnimation>(entity);
            world.add<Remains>(entity);
            break;
        case Pooled::FirePatch:
            world.add<scene::SpriteAnimation>(entity);
            world.add<scene::Tween>(entity);
            world.add<HeatSource>(entity);
            world.add<FirePatch>(entity);
            light();
            break;
        case Pooled::Blob:
            world.add<Spit>(entity);
            light();
            break;
        case Pooled::Ring:
            world.add<Pulse>(entity);
            light();
            break;
        case Pooled::Swarmling:
            world.add<Swarmling>(entity);
            light();
            break;
        case Pooled::Zap:
            world.add<Zap>(entity);
            break;
        case Pooled::Count:
            break;
    }
}

// Whether the pool hands out the entity in use the longest when it is empty. Not a goblin, which would vanish
// before the bearer, nor what hangs on one.
bool recycles(Pooled kind) {
    return kind != Pooled::Goblin && kind != Pooled::Shield && kind != Pooled::BarBack &&
           kind != Pooled::BarFill;
}

// How far the number of entities with a T, switched on or off, is from `size`.
template <typename T>
usize strayed(ecs::World& world, usize size) {
    usize count = 0;
    for ([[maybe_unused]] const auto& each : world.view<const T>()) {
        ++count;
    }
    for ([[maybe_unused]] const auto& each : world.view<const T, const ecs::Disabled>()) {
        ++count;
    }
    return count > size ? count - size : size - count;
}

} // namespace

PoolSizes poolSizes(teserra::u32 stressEnemies) {
    PoolSizes sizes{};
    const auto size = [&](Pooled kind) -> usize& { return sizes[static_cast<usize>(kind)]; };
    size(Pooled::Goblin) = std::max<usize>(kMaxEnemies, stressEnemies) + kSpareGoblins;
    size(Pooled::Shield) = kShields;
    size(Pooled::BarBack) = kBars;
    size(Pooled::BarFill) = kBars;
    size(Pooled::Gold) = balance::kMaxGold;
    size(Pooled::Arrow) = kArrows;
    size(Pooled::Number) = kMaxFloating + kSpareWords;
    size(Pooled::Remains) = kMaxRemains;
    size(Pooled::Husk) = kMaxHusks;
    size(Pooled::Zap) = kMaxZaps;
    size(Pooled::FirePatch) = balance::kMaxPatches;
    size(Pooled::Blob) = stressEnemies > 0 ? balance::kMaxSpits : kBlobs;
    size(Pooled::Swarmling) = balance::kMaxSwarm;
    size(Pooled::Ring) = kRings;
    return sizes;
}

bool Pools::buildNext(ecs::World& world) {
    if (ready()) {
        return false;
    }
    const auto kind = static_cast<Pooled>(m_built);
    m_pools[m_built] = std::make_unique<ecs::EntityPool>(
        world,
        ecs::EntityPoolConfig{.size = m_sizes[m_built],
                              .whenEmpty = recycles(kind) ? ecs::PoolExhausted::RecycleOldest
                                                          : ecs::PoolExhausted::Fail},
        [kind](ecs::World& in, ecs::Entity entity) { build(in, entity, kind); });
    ++m_built;
    return true;
}

teserra::f32 Pools::progress() const noexcept {
    usize made = 0;
    usize all = 0;
    for (usize kind = 0; kind < kPooledKinds; ++kind) {
        all += m_sizes[kind];
        made += kind < m_built ? m_sizes[kind] : 0;
    }
    return all > 0 ? static_cast<teserra::f32>(made) / static_cast<teserra::f32>(all) : 1.0F;
}

usize Pools::strays(ecs::World& world) const {
    const auto size = [this](Pooled kind) { return m_sizes[static_cast<usize>(kind)]; };
    return strayed<Spark>(world, size(Pooled::Gold)) + strayed<Bolt>(world, size(Pooled::Arrow)) +
           strayed<Floating>(world, size(Pooled::Number)) +
           strayed<Remains>(world, size(Pooled::Remains) + size(Pooled::Husk)) +
           strayed<Zap>(world, size(Pooled::Zap)) + strayed<FirePatch>(world, size(Pooled::FirePatch)) +
           strayed<Spit>(world, size(Pooled::Blob)) + strayed<Swarmling>(world, size(Pooled::Swarmling)) +
           strayed<Pulse>(world, size(Pooled::Ring)) + strayed<GuardShield>(world, size(Pooled::Shield)) +
           strayed<EnemyBar>(world, size(Pooled::BarFill));
}

void Pools::discard(ecs::World& world, ecs::Entity entity) {
    for (const std::unique_ptr<ecs::EntityPool>& pool : m_pools) {
        if (pool != nullptr && pool->owns(entity)) {
            pool->release(entity);
            return;
        }
    }
    world.destroy(entity);
}

} // namespace lantern
