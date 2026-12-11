#include <teserra/ecs/entity_pool.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>

namespace teserra::ecs {

EntityPool::EntityPool(World& world, EntityPoolConfig config, const Builder& build)
    : m_world(&world), m_whenEmpty(config.whenEmpty) {
    m_slots.reserve(config.size);
    m_free.reserve(config.size);
    u32 highest = 0;
    for (usize index = 0; index < config.size; ++index) {
        const Entity entity = world.create();
        if (build) {
            build(world, entity);
        }
        world.disable(entity);
        m_slots.push_back({.entity = entity});
        highest = std::max(highest, entity.index());
    }
    if (config.size > 0) {
        m_slotOfIndex.assign(static_cast<usize>(highest) + 1, kNone);
    }
    // The first slot is handed out first.
    for (usize slot = config.size; slot > 0; --slot) {
        m_free.push_back(static_cast<u32>(slot - 1));
        m_slotOfIndex[m_slots[slot - 1].entity.index()] = static_cast<u32>(slot - 1);
    }
}

u32 EntityPool::slotOf(Entity entity) const noexcept {
    if (entity.index() >= m_slotOfIndex.size()) {
        return kNone;
    }
    const u32 slot = m_slotOfIndex[entity.index()];
    return slot != kNone && m_slots[slot].entity == entity ? slot : kNone;
}

bool EntityPool::isInUse(Entity entity) const noexcept {
    const u32 slot = slotOf(entity);
    return slot != kNone && m_slots[slot].inUse;
}

void EntityPool::linkNewest(u32 slot) noexcept {
    Slot& added = m_slots[slot];
    added.older = m_newest;
    added.newer = kNone;
    if (m_newest != kNone) {
        m_slots[m_newest].newer = slot;
    } else {
        m_oldest = slot;
    }
    m_newest = slot;
}

void EntityPool::unlink(u32 slot) noexcept {
    Slot& removed = m_slots[slot];
    if (removed.older != kNone) {
        m_slots[removed.older].newer = removed.newer;
    } else {
        m_oldest = removed.newer;
    }
    if (removed.newer != kNone) {
        m_slots[removed.newer].older = removed.older;
    } else {
        m_newest = removed.older;
    }
    removed.older = kNone;
    removed.newer = kNone;
}

u32 EntityPool::takeSlot(bool& recycled) {
    recycled = false;
    u32 slot = kNone;
    if (!m_free.empty()) {
        slot = m_free.back();
        m_free.pop_back();
        m_slots[slot].inUse = true;
        linkNewest(slot);
    } else if (m_whenEmpty == PoolExhausted::RecycleOldest && m_oldest != kNone) {
        slot = m_oldest;
        unlink(slot);
        linkNewest(slot);
        recycled = true;
    }
    TESERRA_ASSERT(
        slot == kNone || m_world->isAlive(m_slots[slot].entity),
        "EntityPool: pooled entity {} was destroyed; release pooled entities instead of destroying "
        "them (docs/architecture/ecs.md#entity-pools)",
        slot == kNone ? Entity{} : m_slots[slot].entity);
    return slot;
}

Entity EntityPool::acquire() {
    bool recycled = false;
    const u32 slot = takeSlot(recycled);
    if (slot == kNone) {
        return {};
    }
    const Entity entity = m_slots[slot].entity;
    if (!recycled) {
        m_world->enable(entity);
    }
    return entity;
}

Entity EntityPool::acquire(Commands& commands) {
    TESERRA_ASSERT(&commands.world() == m_world, "EntityPool::acquire() with the Commands of another World");
    bool recycled = false;
    const u32 slot = takeSlot(recycled);
    if (slot == kNone) {
        return {};
    }
    const Entity entity = m_slots[slot].entity;
    if (!recycled) {
        commands.remove<Disabled>(entity);
    }
    return entity;
}

void EntityPool::release(Entity entity) {
    const u32 slot = slotOf(entity);
    TESERRA_ASSERT(slot != kNone && m_slots[slot].inUse,
                   "EntityPool::release() of entity {}, which is not in use", entity);
    if (slot == kNone || !m_slots[slot].inUse) {
        return;
    }
    unlink(slot);
    m_slots[slot].inUse = false;
    m_free.push_back(slot);
    m_world->disable(entity);
}

void EntityPool::release(Commands& commands, Entity entity) {
    TESERRA_ASSERT(&commands.world() == m_world, "EntityPool::release() with the Commands of another World");
    const u32 slot = slotOf(entity);
    TESERRA_ASSERT(slot != kNone && m_slots[slot].inUse,
                   "EntityPool::release() of entity {}, which is not in use", entity);
    if (slot == kNone || !m_slots[slot].inUse) {
        return;
    }
    unlink(slot);
    m_slots[slot].inUse = false;
    m_free.push_back(slot);
    commands.add<Disabled>(entity);
}

} // namespace teserra::ecs
