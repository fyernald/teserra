#pragma once

// Entity pools (docs/architecture/ecs.md#entity-pools, #505): entities made once, up front, and switched on
// and off, so that a busy frame does not pay for creating and destroying hundreds of them.
//
//     ecs::EntityPool goblins(world, {.size = 4000, .whenEmpty = ecs::PoolExhausted::RecycleOldest},
//                             [](ecs::World& world, ecs::Entity goblin) {
//                                 world.add<Transform>(goblin);
//                                 world.add<Health>(goblin);
//                             });
//     const ecs::Entity goblin = goblins.acquire();   // switched on, with whatever it held when released
//     world.get<Health>(goblin) = Health{.value = 10};
//     goblins.release(goblin);                        // switched off: views skip it

#include <teserra/core/types.hpp>
#include <teserra/ecs/commands.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>

#include <functional>
#include <vector>

namespace teserra::ecs {

/// What EntityPool::acquire() does when every entity is in use.
enum class PoolExhausted : u8 {
    /// Returns the null entity.
    Fail,
    /// Hands out the entity that has been in use the longest, still switched on, as if it had been released
    /// and acquired.
    RecycleOldest,
};

/// The settings of an EntityPool.
struct EntityPoolConfig {
    /// The number of entities, made when the pool is.
    usize size = 0;
    /// What acquire() does when every entity is in use.
    PoolExhausted whenEmpty = PoolExhausted::Fail;
};

/// A fixed set of entities of one World that are switched off while they are free (World::disable()).
///
/// The constructor creates `size` entities, calls `build(world, entity)` for each to add its components, and
/// switches them off. After that acquire() and release() allocate nothing. A released entity keeps its
/// components as they were: whoever acquires it sets what it needs. The pool does not destroy its entities;
/// they go with the World, and World::destroyAll() ends the pool too (make a new one). Nothing else may
/// destroy them: release a pooled entity instead of World::destroy() (acquire() asserts when it would hand
/// out one that was destroyed). The World must outlive the pool, and the pool must not move while Commands
/// that mention it are pending (it is not movable). Not thread-safe.
class EntityPool {
public:
    /// Adds the components of a new pooled entity.
    using Builder = std::function<void(World&, Entity)>;

    /// Makes the entities of the pool in `world`; see above.
    EntityPool(World& world, EntityPoolConfig config, const Builder& build);

    EntityPool(const EntityPool&) = delete;
    EntityPool& operator=(const EntityPool&) = delete;
    EntityPool(EntityPool&&) = delete;
    EntityPool& operator=(EntityPool&&) = delete;
    ~EntityPool() = default;

    /// Switches a free entity on and returns it, or, when there is none, the null entity
    /// (PoolExhausted::Fail) or the one in use the longest (PoolExhausted::RecycleOldest, which stays on).
    /// Not while a view iterates; inside a system use acquire(Commands&).
    [[nodiscard]] Entity acquire();
    /// Like acquire(), but switches the entity on when `commands` is applied. The pool counts the entity as
    /// in use at once; the entity is usable in the buffer, as a reserved one is.
    [[nodiscard]] Entity acquire(Commands& commands);

    /// Switches `entity`, which this pool handed out and has not got back, off and frees it.
    /// Not while a view iterates; inside a system use release(Commands&, Entity).
    void release(Entity entity);
    /// Like release(), but switches the entity off when `commands` is applied.
    void release(Commands& commands, Entity entity);

    /// Whether `entity` is one of this pool's and in use.
    [[nodiscard]] bool isInUse(Entity entity) const noexcept;
    /// Whether `entity` is one of this pool's, in use or not.
    [[nodiscard]] bool owns(Entity entity) const noexcept { return slotOf(entity) != kNone; }

    /// The number of entities the pool made.
    [[nodiscard]] usize size() const noexcept { return m_slots.size(); }
    /// The number of free entities.
    [[nodiscard]] usize available() const noexcept { return m_free.size(); }
    /// The number of entities in use.
    [[nodiscard]] usize inUse() const noexcept { return m_slots.size() - m_free.size(); }

private:
    static constexpr u32 kNone = 0xFFFFFFFFU;

    struct Slot {
        Entity entity;
        // The doubly linked list of the entities in use, oldest first.
        u32 older = kNone;
        u32 newer = kNone;
        bool inUse = false;
    };

    // The slot of `entity`, or kNone if it is not this pool's.
    [[nodiscard]] u32 slotOf(Entity entity) const noexcept;
    // Takes a slot to hand out: a free one, or the oldest in use if the policy says so; kNone if neither.
    // `recycled` is set when it was in use.
    [[nodiscard]] u32 takeSlot(bool& recycled);
    void linkNewest(u32 slot) noexcept;
    void unlink(u32 slot) noexcept;

    World* m_world;
    PoolExhausted m_whenEmpty;
    std::vector<Slot> m_slots;
    std::vector<u32> m_free;        // slots, a stack with room for all of them
    std::vector<u32> m_slotOfIndex; // by entity index; kNone for entities that are not this pool's
    u32 m_oldest = kNone;
    u32 m_newest = kNone;
};

} // namespace teserra::ecs
