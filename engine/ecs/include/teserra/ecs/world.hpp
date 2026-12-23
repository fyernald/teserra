#pragma once

// The World: owner of entities and their components (docs/architecture/ecs.md#concepts).

#include <teserra/core/assert.hpp>
#include <teserra/core/handle_pool.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/component_pool.hpp>
#include <teserra/ecs/disabled.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/ecs/view.hpp>

#include <algorithm>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace teserra::ecs {

class Commands;

/// A type a World can hold as a resource (a typed per-world singleton): any object type that is not
/// cv-qualified. It need not be movable; resources never move.
template <typename T>
concept Resource = std::is_object_v<T> && std::is_same_v<T, std::remove_cv_t<T>>;

/// A set of entities and their components. Several worlds can coexist (tests, editor previews); each hands
/// out its own entities. Not thread-safe.
///
///     ecs::World world;
///     const ecs::Entity player = world.create();
///     world.add<Velocity>(player, Vec3{1.0F, 0.0F, 0.0F});
///     world.add<Enemy>(player);                    // a tag: no data
///     world.get<Velocity>(player).value.x += 1.0F;
///     world.destroy(player);                       // removes its components; player is stale from now on
class World {
public:
    /// An empty world. It starts with the pool of Disabled, so that views always find it and parallel systems
    /// never create it.
    World() { static_cast<void>(pool<Disabled>()); }
    /// Destroys the resources in reverse insertion order, then the entities and their components.
    ~World() { clearResources(); }

    World(const World&) = delete;
    World& operator=(const World&) = delete;
    /// Takes the entities, components and resources of the other world, which is empty afterwards.
    World(World&&) noexcept = default;
    /// Destroys this world's resources and takes the contents of `other`, which is empty afterwards.
    World& operator=(World&& other) noexcept {
        if (this != &other) {
            clearResources(); // in reverse insertion order, before the pools, as in the destructor
            m_entities = std::move(other.m_entities);
            m_pendingCount = std::exchange(other.m_pendingCount, 0);
            m_iterating = std::exchange(other.m_iterating, 0);
            m_visitingComponents = std::exchange(other.m_visitingComponents, 0);
            m_parallelSystems = std::exchange(other.m_parallelSystems, false);
            m_pools = std::move(other.m_pools);
            m_resources = std::move(other.m_resources);
        }
        return *this;
    }

    /// A new live entity. Indices of destroyed entities are reused in the order they were freed, with a new
    /// generation, so stale entities stay detectable for as long as possible.
    [[nodiscard]] Entity create();
    /// Destroys a live entity and its components; it is stale from now on. Destroying a null or stale entity
    /// is a programmer error (asserted).
    void destroy(Entity entity);
    /// Destroys every live entity and its components; the resources stay. Entities that Commands reserved
    /// but have not applied yet are left alone. Like destroy(), not during forEachEntity() (asserted).
    void destroyAll();
    /// Whether `entity` was created by this world and not destroyed since. Never asserts.
    [[nodiscard]] bool isAlive(Entity entity) const noexcept {
        const EntityRecord* record = m_entities.tryGet(entity);
        return record != nullptr && !record->pending;
    }
    /// The number of live entities.
    [[nodiscard]] usize entityCount() const noexcept { return m_entities.size() - m_pendingCount; }

    /// Calls `function(entity)` for every live entity, in index order. The function must not create or
    /// destroy entities (asserted); structural changes during iteration go through Commands.
    template <typename Function>
    void forEachEntity(Function&& function) const {
        const IterationScope scope(m_iterating);
        m_entities.forEach([&](Entity entity, const EntityRecord& record) {
            if (!record.pending) {
                function(entity);
            }
        });
    }

    /// Calls `function(const ComponentMeta& meta, const void* data)` for every component `entity` has, tags
    /// included, in the order of their TypeKeys. `data` is the component's memory, laid out as `meta.fields`
    /// describe, or nullptr for a tag; read-only (debug tools, the inspector). The entity must be alive
    /// (asserted). The function must not create or destroy entities, add or remove components of the type it
    /// is visiting, or add a component type the world has never seen (all asserted).
    template <typename Function>
    void forEachComponent(Entity entity, Function&& function) const {
        TESERRA_ASSERT(isAlive(entity), "World::forEachComponent() on entity {}, which is not alive", entity);
        const IterationScope entities(m_iterating);
        const IterationScope components(m_visitingComponents);
        for (const PoolEntry& entry : m_pools) {
            if (entry.pool->has(entity)) {
                const ComponentPoolBase::Lock lock = entry.pool->lock();
                function(entry.pool->meta(), entry.pool->data(entity));
            }
        }
    }

    // Components. The entity must be alive, and it must have (get, remove) or lack (add) the component; both
    // are asserted. References stay valid until the next add or remove of that component type.

    /// Gives `entity` a T constructed from `args` and returns it.
    template <Component T, typename... Args>
        requires(!std::is_empty_v<T>)
    T& add(Entity entity, Args&&... args) {
        ComponentPool<T>& target = pool<T>();
        requireAbsent(entity, target);
        return target.add(entity, std::forward<Args>(args)...);
    }
    /// Gives `entity` the tag T.
    template <Component T>
        requires std::is_empty_v<T>
    void add(Entity entity) {
        ComponentPool<T>& target = pool<T>();
        requireAbsent(entity, target);
        target.add(entity);
    }
    /// Removes the entity's T, which it must have (asserted).
    template <Component T>
    void remove(Entity entity) {
        ComponentPool<T>* target = tryPool<T>();
        TESERRA_ASSERT(isAlive(entity) && target != nullptr && target->has(entity),
                       "Removing {} from entity {}, which does not have it", componentName<T>(), entity);
        if (target != nullptr && target->has(entity)) {
            target->remove(entity);
        }
    }
    /// Whether the entity has a T, tags included.
    template <Component T>
    [[nodiscard]] bool has(Entity entity) const {
        const ComponentPool<T>* found = tryPool<T>();
        return found != nullptr && found->has(entity);
    }
    /// Switches `entity` off: views skip it from now on, as if it did not exist, but it keeps its components
    /// and memory (docs/architecture/ecs.md#entity-pools). A structural change, so not while a view
    /// iterates. Does nothing if it is off already. The entity must be alive (asserted).
    void disable(Entity entity) {
        TESERRA_ASSERT(isAlive(entity), "Disabling entity {}, which is not alive", entity);
        ComponentPool<Disabled>& target = pool<Disabled>();
        if (!target.has(entity)) {
            target.add(entity);
        }
    }
    /// Switches `entity` back on. Does nothing if it is on already. The entity must be alive (asserted).
    void enable(Entity entity) {
        TESERRA_ASSERT(isAlive(entity), "Enabling entity {}, which is not alive", entity);
        ComponentPool<Disabled>& target = pool<Disabled>();
        if (target.has(entity)) {
            target.remove(entity);
        }
    }
    /// Whether `entity` is switched off. False for entities that are not alive.
    [[nodiscard]] bool isDisabled(Entity entity) const { return isAlive(entity) && has<Disabled>(entity); }
    /// The entity's T, which it must have (asserted). Not for tags.
    template <Component T>
        requires(!std::is_empty_v<T>)
    [[nodiscard]] T& get(Entity entity) {
        T* component = tryGet<T>(entity);
        TESERRA_ASSERT(component != nullptr, "Entity {} has no {}", entity, componentName<T>());
        return *component;
    }
    /// The entity's T, or nullptr if it has none (or is not alive).
    template <Component T>
        requires(!std::is_empty_v<T>)
    [[nodiscard]] T* tryGet(Entity entity) {
        ComponentPool<T>* found = tryPool<T>();
        return found != nullptr ? found->tryGet(entity) : nullptr;
    }

    /// The pool of T, created on first use. Views keep pointers to pools, so iteration never looks them up.
    template <Component T>
    [[nodiscard]] ComponentPool<T>& pool() {
        if (ComponentPool<T>* found = tryPool<T>()) {
            return *found;
        }
        TESERRA_ASSERT(m_visitingComponents == 0,
                       "World: a first {} added during forEachComponent(); use Commands to defer it",
                       componentName<T>());
        auto created = std::make_unique<ComponentPool<T>>();
        ComponentPool<T>& result = *created;
        const TypeKey key = componentMeta<T>().key;
        m_pools.insert(std::ranges::lower_bound(m_pools, key, {}, &PoolEntry::key),
                       PoolEntry{.key = key, .pool = std::move(created)});
        return result;
    }
    /// The pool of T, or nullptr if no entity of this world ever had a T.
    template <Component T>
    [[nodiscard]] ComponentPool<T>* tryPool() {
        return static_cast<ComponentPool<T>*>(findPool(componentMeta<T>()));
    }
    template <Component T>
    /// The pool of components of type T for reading, or nullptr if none was ever added.
    [[nodiscard]] const ComponentPool<T>* tryPool() const {
        return static_cast<const ComponentPool<T>*>(findPool(componentMeta<T>()));
    }
    /// The entities with all of `Included` and none of `Excluded` (docs/architecture/ecs.md#views):
    ///
    ///     for (auto [entity, transform, velocity] : world.view<Transform, const Velocity>(exclude<Frozen>))
    ///
    /// const types are read-only. Entities that are switched off (disable()) are left out, unless the view
    /// names Disabled. Creates the pools of types this world has not seen yet, so that the view never looks
    /// them up while it iterates.
    template <ViewComponent... Included, Component... Excluded>
    [[nodiscard]] View<TypeList<Included...>, TypeList<Excluded...>>
    view(Exclude<Excluded...> /*exclude*/ = {}) {
        return {std::tuple{&pool<std::remove_const_t<Included>>()...}, std::tuple{&pool<Excluded>()...},
                &pool<Disabled>()};
    }

    /// The number of component pools, one per component type this world has seen, Disabled included.
    [[nodiscard]] usize poolCount() const noexcept { return m_pools.size(); }

    // Resources: typed per-world singletons (docs/architecture/ecs.md#resources-and-events), named like
    // components (TESERRA_COMPONENT registers a stable name for either). References stay valid until the
    // resource is removed or the World is destroyed.

    /// Constructs a T from `args` as this world's T resource and returns it. The world must not have one yet
    /// (asserted); replacing is removeResource() followed by insertResource(), or an assignment through
    /// resource().
    template <Resource T, typename... Args>
    T& insertResource(Args&&... args) {
        TESERRA_ASSERT(findResource(typeKey<T>(), componentName<T>()) == nullptr,
                       "World already has resource {}", componentName<T>());
        auto holder = std::make_unique<ResourceHolder<T>>(std::forward<Args>(args)...);
        T& value = holder->value;
        m_resources.push_back({.key = typeKey<T>(), .name = componentName<T>(), .holder = std::move(holder)});
        return value;
    }

    /// This world's T resource, which must exist (asserted).
    template <Resource T>
    [[nodiscard]] T& resource() {
        T* found = tryResource<T>();
        TESERRA_ASSERT(found != nullptr, "World has no resource {}", componentName<T>());
        return *found;
    }
    template <Resource T>
    /// The resource of type T for reading, which must exist (asserted).
    [[nodiscard]] const T& resource() const {
        const T* found = tryResource<T>();
        TESERRA_ASSERT(found != nullptr, "World has no resource {}", componentName<T>());
        return *found;
    }

    /// This world's T resource, or nullptr.
    template <Resource T>
    [[nodiscard]] T* tryResource() {
        ResourceBase* found = findResource(typeKey<T>(), componentName<T>());
        return found != nullptr ? &static_cast<ResourceHolder<T>*>(found)->value : nullptr;
    }
    template <Resource T>
    /// The resource of type T for reading, or nullptr if there is none.
    [[nodiscard]] const T* tryResource() const {
        const ResourceBase* found = findResource(typeKey<T>(), componentName<T>());
        return found != nullptr ? &static_cast<const ResourceHolder<T>*>(found)->value : nullptr;
    }

    /// Whether the world has a T resource.
    template <Resource T>
    [[nodiscard]] bool hasResource() const {
        return findResource(typeKey<T>(), componentName<T>()) != nullptr;
    }

    /// Destroys this world's T resource, which must exist (asserted).
    template <Resource T>
    void removeResource() {
        const auto found = std::ranges::find(m_resources, typeKey<T>(), &ResourceEntry::key);
        TESERRA_ASSERT(found != m_resources.end(), "World has no resource {}", componentName<T>());
        if (found != m_resources.end()) {
            m_resources.erase(found);
        }
    }

    /// The number of resources.
    [[nodiscard]] usize resourceCount() const noexcept { return m_resources.size(); }

private:
    friend class Commands;

    // The pool provides the generations and the free list. A pending entity was reserved by Commands and is
    // not alive until the commands are applied.
    struct EntityRecord {
        bool pending = false;
    };

    // Commands (docs/architecture/ecs.md#structural-changes-commands). reserve() returns the entity create()
    // would have, from the same free list, but pending. It is allowed during forEachEntity(): HandlePool
    // walks its slots by index, and the callback above holds no reference across the user's function.
    [[nodiscard]] Entity reserve();
    // Set by the Schedule while systems run on several threads: reserve() changes the entity table that the
    // other systems read, so it asserts then.
    friend class Schedule;
    bool m_parallelSystems = false;
    // Makes a reserved entity alive.
    void commitReserved(Entity entity);
    // Releases a reserved entity that was never committed; copies of it become stale.
    void releaseReserved(Entity entity);
    // Whether `entity` is a reserved entity that is not alive yet.
    [[nodiscard]] bool isReserved(Entity entity) const noexcept {
        const EntityRecord* record = m_entities.tryGet(entity);
        return record != nullptr && record->pending;
    }

    // Counts nested forEachEntity() calls, also when the function throws (test assert handlers do).
    class IterationScope {
    public:
        explicit IterationScope(u32& depth) noexcept
            : m_depth(depth) {
            ++m_depth;
        }
        ~IterationScope() { --m_depth; }
        IterationScope(const IterationScope&) = delete;
        IterationScope& operator=(const IterationScope&) = delete;
        IterationScope(IterationScope&&) = delete;
        IterationScope& operator=(IterationScope&&) = delete;

    private:
        u32& m_depth;
    };

    // The pool of the type `meta` describes, or nullptr. Not noexcept: it asserts on a TypeKey collision, and
    // test assert handlers throw.
    [[nodiscard]] ComponentPoolBase* findPool(const ComponentMeta& meta) const {
        const auto found = std::ranges::lower_bound(m_pools, meta.key, {}, &PoolEntry::key);
        if (found == m_pools.end() || found->key != meta.key) {
            return nullptr;
        }
        // A key names one type: two types whose names hash alike cannot share a world.
        TESERRA_ASSERT(&found->pool->meta() == &meta,
                       "Component types {} and {} have the same TypeKey; register a different name for one",
                       found->pool->meta().name, meta.name);
        return found->pool.get();
    }

    void requireAbsent([[maybe_unused]] Entity entity,
                       [[maybe_unused]] const ComponentPoolBase& target) const {
        TESERRA_ASSERT(isAlive(entity), "Adding {} to entity {}, which is not alive", target.meta().name,
                       entity);
        TESERRA_ASSERT(!target.has(entity), "Entity {} already has {}", entity, target.meta().name);
    }

    HandlePool<EntityRecord, EntityTag> m_entities;
    usize m_pendingCount = 0;
    mutable u32 m_iterating = 0;
    // Counts nested forEachComponent() calls: no pool may be created meanwhile.
    mutable u32 m_visitingComponents = 0;
    // Sorted by key: a world has a few dozen component types, views cache their pools, and a vector moves
    // without allocating, unlike a hash map.
    struct PoolEntry {
        TypeKey key;
        std::unique_ptr<ComponentPoolBase> pool;
    };
    std::vector<PoolEntry> m_pools;

    struct ResourceBase {
        ResourceBase() = default;
        virtual ~ResourceBase() = default;
        ResourceBase(const ResourceBase&) = delete;
        ResourceBase& operator=(const ResourceBase&) = delete;
        ResourceBase(ResourceBase&&) = delete;
        ResourceBase& operator=(ResourceBase&&) = delete;
    };
    template <typename T>
    struct ResourceHolder final : ResourceBase {
        template <typename... Args>
        explicit ResourceHolder(Args&&... args)
            : value(std::forward<Args>(args)...) {}
        T value;
    };
    // In insertion order, searched linearly: a world has a handful of resources.
    struct ResourceEntry {
        TypeKey key;
        std::string_view name;
        std::unique_ptr<ResourceBase> holder;
    };
    std::vector<ResourceEntry> m_resources;

    // The resource with `key`, or nullptr. Asserts if a different type has the same key, as findPool() does.
    [[nodiscard]] ResourceBase* findResource(TypeKey key, [[maybe_unused]] std::string_view name) const {
        const auto found = std::ranges::find(m_resources, key, &ResourceEntry::key);
        if (found == m_resources.end()) {
            return nullptr;
        }
        TESERRA_ASSERT(found->name == name,
                       "Resource types {} and {} have the same TypeKey; register a different name for one",
                       found->name, name);
        return found->holder.get();
    }

    // Destroys the resources in reverse insertion order.
    void clearResources() noexcept {
        while (!m_resources.empty()) {
            m_resources.pop_back();
        }
    }
};

} // namespace teserra::ecs
