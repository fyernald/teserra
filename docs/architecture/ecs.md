# Entity Component System

Teserra's ECS (`teserra_ecs`, layer 4) is written from scratch ([ADR-0007](../adr/0007-custom-ecs.md)) using sparse-set storage ([ADR-0019](../adr/0019-ecs-storage-sparse-sets.md)). It depends only on `teserra_core`; it knows nothing about rendering, assets or windows. The scene layer (`teserra_scene`) builds on it.

## Scope

| v1 (v0.1) | Future |
|---|---|
| `World`, generational `Entity`, sparse-set pools, multi-component views with exclusion | Owning groups / sorted pools (benchmark-driven) |
| Deferred structural changes (`Commands`) | Component add/remove hooks (observers) |
| Per-world resources and double-buffered events | Relations (parent/child as first-class ECS feature) |
| `Schedule` with phases, ordering constraints, declared data access, single-threaded execution | Parallel executor using declared access |
| Component metadata (name, size, alignment, lifecycle, optional fields) | Serialization, prefabs, editor inspection, scripting bindings |

## Concepts

```mermaid
flowchart LR
    W[World] --> E[Entity registry<br/>index + generation]
    W --> P[Component pools<br/>one sparse set per type]
    W --> R[Resources<br/>typed per-world singletons]
    W --> EV[Events&lt;T&gt;<br/>double-buffered queues]
    S[Schedule] -->|runs| SYS[Systems]
    SYS -->|views, commands| W
```

- **World:** owns entities, component pools, resources and event queues. Several worlds can coexist (tests, editor previews). Entities never move between worlds.
- **Entity:** `ecs::Entity`, a generational handle ([ADR-0020](../adr/0020-generational-handles.md)): 32-bit index + 32-bit generation. Null entity = default-constructed.
- **Component:** any C++ type that is move-constructible and destructible. No base class, no virtuals. Empty types are **tags** and store no data.
- **View:** iteration over all entities that have a set of components (and optionally lack others).
- **System:** a callable taking `SystemContext&`, registered in a `Schedule` with a name, phase, ordering and declared data access.
- **Resource:** a typed per-world singleton (`Time`, `Input` snapshot, `Gravity`), the replacement for global variables.
- **Event:** typed message queues for decoupled communication (`CollisionStarted`, `PlayerDied`).

## Entities

- The registry stores one `u32 generation` per index and a FIFO free list of indices.
- `create()` pops a free index (or appends) and returns `{index, generation}`. Live generations start at 1.
- `destroy(e)` removes all of the entity's components, increments the generation and enqueues the index. Destroying a stale entity is a programmer error (assert); `isAlive(e)` checks without asserting.
- `destroy(e)` asks each pool to remove the entity (O(number of pools)). A per-entity component bitmask, so that destroy visits only the entity's pools, was measured in #145 and not adopted: adding and removing a component got 25% slower and destroying with 3 pools 15% slower, while destroying among 32 component types showed no gain beyond the run-to-run noise. The pool visits are sequential sparse-array lookups (destroy walks entities in index order), so they cost little.
- `World` (`<teserra/ecs/world.hpp>`): `create()`, `destroy(e)`, `isAlive(e)`, `entityCount()` and `forEachEntity(f)` over the live entities in index order. `ecs::Entity` (`<teserra/ecs/entity.hpp>`) is `Handle<EntityTag>`, and the registry is core's `HandlePool` (FIFO reuse, generations from 1, an index retired at the maximum generation instead of wrapping). `create()` and `destroy()` assert while `forEachEntity()` runs: structural changes during iteration go through `Commands`. `forEachComponent(e, f)` (#300) visits an entity's components as `(const ComponentMeta&, const void* data)`, read-only, for debug tools such as the inspector; `data` is null for tags, and creating or destroying entities, changing the visited type's pool, or adding a type the world has never seen asserts meanwhile.

## Component storage

Each component type has a `ComponentPool<T>`, a sparse set:

```mermaid
flowchart LR
    subgraph Sparse["sparse (paged by entity index)"]
        s0["[0] → 2"]
        s1["[1] → -"]
        s2["[2] → 0"]
        s3["[3] → 1"]
    end
    subgraph Dense["dense entities"]
        d0["0: e2"]
        d1["1: e3"]
        d2["2: e0"]
    end
    subgraph Data["dense components"]
        c0["0: T(e2)"]
        c1["1: T(e3)"]
        c2["2: T(e0)"]
    end
    s0 --> d2
    s2 --> d0
    s3 --> d1
    d0 --- c0
    d1 --- c1
    d2 --- c2
```

- **Sparse** array: entity index → dense index, allocated in pages (4096 entries) on demand, so rare components do not allocate the full index range.
- **Dense** arrays: entities and components packed contiguously in the same order. Single-component iteration is a linear walk.
- **Add:** append to dense arrays, write sparse entry. **Remove:** swap the last element into the hole, pop, fix the moved entity's sparse entry (swap-and-pop). Both O(1).
- Membership checks also compare the stored entity's generation, so stale entities never match.
- Pointers/references to components are valid until the next structural change **of that pool**. Code must not hold component pointers across frames; hold the `Entity` instead.
- Iteration order is unspecified and changes after removals.
- `ComponentPool<T>` (`<teserra/ecs/component_pool.hpp>`): `add`, `remove`, `has`, `get`, `tryGet`, and `entities()` / `components()` spans in dense order. **Tags** (empty types) keep only their entities: no component array, no `get`. `lock()` returns an RAII `ComponentPoolBase::Lock`; adding or removing while one lives asserts (views take one). `allocatedPages()` reports the sparse pages in use.
- `World` component API: `add<T>(e, args...)` (returns `T&`; nothing for tags), `remove<T>(e)`, `has<T>(e)`, `get<T>(e)`, `tryGet<T>(e)`, `pool<T>()` (created on first use) and `tryPool<T>()`. Adding a component the entity has, removing or getting one it lacks, or using a dead entity asserts. `destroy(e)` removes the entity from every pool. Pools are kept in a vector sorted by `TypeKey` (a world has a few dozen types, and views cache their pools), which keeps `World`'s move `noexcept`.

### Component types and metadata

```cpp
struct Velocity { Vec3 value; };
struct Enemy {};                       // tag

TESERRA_COMPONENT(Velocity, "Velocity");  // optional explicit registration with a stable name, at global scope
```

- Each component type has a `TypeKey` (`<teserra/ecs/type_key.hpp>`): the 64-bit FNV-1a hash of a stable type name (explicit name if registered through `ComponentName<T>::kName`, otherwise the compiler's spelling from `std::source_location` without `struct ` / `class ` / `enum `, namespaces kept). A golden test pins `typeKey("Velocity")`. Register the name of anything that is saved or sent: compilers may spell templates differently. TypeKeys are stable across builds and across shared-library boundaries (no reliance on static counters or RTTI).
- The world maps `TypeKey` → pool. Views cache pool pointers once at creation, so iteration never hashes.
- `ComponentMeta` (`componentMeta<T>()`, `<teserra/ecs/component_meta.hpp>`) records key, name, size, alignment, whether the type is a tag, and type-erased move-construct and destroy functions. Optional **field descriptors** (`name`, `offset`, `FieldType`) are registered by specializing `ComponentFields<T>` with `static constexpr std::array<FieldDescriptor, N> kFields`, or with one line, `TESERRA_FIELDS(Type, a, b, c)` (#660), which lists the members in order and takes each one's type and offset from the member itself (up to 32; the type has to be standard-layout). The field types are `Bool`, `I32`, `U32`, `I16`, `U8`, `F32`, `Vec2`, `Vec3`, `Vec4`, `Quat`, `Color`, `Rect`, `Entity`, `String` (a `std::string`) and `Enum`. An enum field needs `TESERRA_ENUM(Type, A, B, C)` for its enum, which names the values (and keeps the number of each, so listing them in another order changes nothing): scene files and the inspector write the names, not the numbers, so reordering an enum does not change a saved file. A member of another type (a `std::variant`, an `Asset<T>`, a container) fails to compile in `TESERRA_FIELDS`: describe such a component by hand, or give it a codec once scene files have them (#662). The editor inspector reads the descriptors today; scene files (ADR-0034) and scripting bindings will, without changing component definitions ([ADR-0014](../adr/0014-scripting-deferred.md)).
- **Names a scene can rely on** (#660). `hasRegisteredName<T>()` tells a name registered with `TESERRA_COMPONENT` from the compiler's spelling. Every authored built-in that a scene saves has a registered, namespace-free name (`Transform`, `Parent`, `Camera`, the camera components, `ParallaxLayer`, `SpriteRenderer`, `Collider`, `Tilemap`, `Text`, `ParticleEmitter`, `AudioSource`, the `Ui*` components and the rest), checked by a test that also fails on two components with one name. Derived and runtime components (`GlobalTransform`, `Children`, `UiResolved`, `UiWidgetState`, events, resources) are not saved. A game that registers a component under a name an engine component has gets the check of the world (two types with one `TypeKey` cannot share it): name game components for the game.

## Views

```cpp
// All entities with Transform and Velocity, but not Frozen
for (auto [entity, transform, velocity] : world.view<Transform, const Velocity>(exclude<Frozen>)) {
    transform.position += velocity.value * dt;
}

world.each<Transform, const Velocity>([dt](Entity, Transform& t, const Velocity& v) {
    t.position += v.value * dt;
});
```

- A view iterates the **smallest** included pool and checks membership in the others and non-membership in excluded pools.
- `const` component types in the view express read-only access (used by access validation).
- **No structural changes during iteration** to pools touched by the view. Debug builds keep an iteration lock count per pool and assert on add/remove/destroy while locked. Use `Commands` instead.
- `World::view<Included...>(exclude<Excluded...>)` returns a `View` (`<teserra/ecs/view.hpp>`). Each element is a `std::tuple<Entity, Included&...>` for structured bindings; a `const` type gives a `const&`, so writing to it does not compile; a tag in the included list binds to a shared empty object. The view picks its smallest included pool as leader when it is created, holds a `ComponentPoolBase::Lock` on every included and excluded pool for its lifetime, and is neither copyable nor movable. It creates missing pools up front, so iteration never looks them up, and iterating allocates nothing. `each(f)` calls `f(entity, components...)`.
- `examples/ecs_sandbox` (console) creates 100 000 entities and prints the time of creating them, of views with two and three components and with an exclusion, of `each()`, and of removing and destroying.

## Entity pools

Something that appears and disappears all the time (enemies, pickups, arrows, effects) can be made once, before the busy part, and switched on and off, so that a busy frame does not pay for creating and destroying hundreds of entities (#505).

```cpp
ecs::EntityPool goblins(world, {.size = 4000, .whenEmpty = ecs::PoolExhausted::RecycleOldest},
                        [](ecs::World& world, ecs::Entity goblin) {
                            world.add<Transform>(goblin);
                            world.add<Health>(goblin);
                        });
const ecs::Entity goblin = goblins.acquire();   // switched on
world.get<Health>(goblin) = Health{.points = 10};
goblins.release(goblin);                        // switched off: views skip it
```

- **Switched off is a tag.** `World::disable(entity)` adds the `ecs::Disabled` tag (`<teserra/ecs/disabled.hpp>`) and `enable()` removes it; `isDisabled()` asks. In sparse sets that is an O(1) insert or swap-and-pop on one pool and moves no component data, so there is no archetype move to pay for.
- **Every view skips it.** `World::view()` and `SystemContext::view()` leave out entities with `Disabled` without being asked, so rendering, collision, transforms, the hierarchy and the game's systems see a switched-off entity as absent with no change of their own. Every view locks the `Disabled` pool like its other pools, so switching an entity while a view iterates asserts; use `Commands`. When nothing is switched off, a view skips the check altogether. A view that names `Disabled` (`view<Disabled>()` or `exclude<Disabled>`) decides for itself: that is how the inspector or a pool lists them. The world creates the `Disabled` pool itself, so views and parallel systems never do.
- **Alive, but hidden.** A switched-off entity keeps its components and memory, `get<T>()` still works on it, `isAlive()` is true, and `entityCount()` and `forEachEntity()` count it. Entities that refer to it (a parent, a target) keep the reference, so what a reference to a free entity means is for the pool's creator to decide.
- **`EntityPool`** (`<teserra/ecs/entity_pool.hpp>`) creates `size` entities in its constructor, calls the build function to add their components, and switches them off. `acquire()` switches one on and returns it, `release()` switches it off; once the pool is built neither allocates (`tests/` count it). A released entity keeps its components, so whoever acquires it sets what it needs.
- **When the pool is empty,** `PoolExhausted::Fail` returns the null entity, and `RecycleOldest` returns the entity that has been in use the longest, still on, as if it had been released and acquired. A list of the entities in use, oldest first, makes both O(1).
- **Inside a system** `acquire(commands)` and `release(commands, entity)` count the entity at once and defer the switch to the buffer, like every structural change.
- **The pool does not destroy its entities:** they go with the world, and `World::destroyAll()` ends the pool too. Nothing else may destroy them either: a system that destroys what dies releases pooled entities instead (`owns()` tells them apart). `acquire()` asserts, naming the pool, when it would hand out an entity that `World::destroy()` destroyed (#563), including one recycled by `RecycleOldest`.
- **Measured** in `benchmarks/ecs/ecs_bench.cpp`: 10 000 entities with three components created and destroyed against acquired and released, and a view over 100 000 entities with and without 10 000 switched off.

## Structural changes: Commands

```cpp
void spawnBullets(SystemContext& ctx) {
    for (auto [e, gun, transform] : ctx.view<Gun, const Transform>()) {
        if (gun.cooldown <= 0.0f) {
            Entity bullet = ctx.commands().create();
            ctx.commands().add<Transform>(bullet, transform);
            ctx.commands().add<Velocity>(bullet, {gun.direction * gun.muzzleSpeed});
            gun.cooldown = gun.fireInterval;
        }
    }
}
```

- `Commands` records creates, destroys, adds and removes into a reused buffer. Entities created through commands get reserved IDs immediately (usable in the same buffer).
- Commands are applied at **sync points**: after each schedule phase, in recording order. This makes structural changes deterministic.
- `ecs::Commands` (`<teserra/ecs/commands.hpp>`) records for one World; until the Schedule exists, the caller calls `apply()`. Each applied command has the checks of the World call it makes (adding twice, removing what is missing, destroying a dead entity, a pool locked by a view all assert); recording asserts that the entity is alive or reserved.
- **Reserved entities:** `create()` returns the entity `World::create()` would have, from the same free list, marked pending. It is not alive (`isAlive()`, `entityCount()` and `forEachEntity()` skip it) until the buffer is applied; `clear()` or destroying the buffer releases it with a new generation. Reserving is allowed during `forEachEntity()`, where `World::create()` is not.
- **Storage:** records in a vector, and components constructed at record time in 16 KiB chunks that never move (so `std::string` and other types that are not trivially relocatable stay valid), aligned to 64 bytes at most. Both are kept between applies: recording and applying allocate nothing in steady state.

## Resources and events

- `world.insertResource<T>(value)`, `world.resource<T>()`, `world.tryResource<T>()`. Engine services exposed to gameplay (time, input state, asset registry access, debug draw) are resources or members of `SystemContext`, never globals.
- Resources (`World::insertResource`, `resource`, `tryResource`, `hasResource`, `removeResource`) can be any object type that is not cv-qualified, movable or not: they are constructed in place and never move, so references stay valid until the resource is removed. They are named and keyed like components. A missing resource, or inserting one twice, asserts with the type name. The World destroys its resources in reverse insertion order, before its entities and components; move-assigning a World over another does the same for the old one.
- `Events<T>` is double-buffered: events sent in frame N can be read during frames N and N+1, then are dropped. Each reader keeps a cursor, so several systems can read the same events once each.
  - **Today** (`<teserra/ecs/events.hpp>`, #99): `Events<T>` is a resource. `send()` appends; `update()` starts the next frame (the previous frame's events are dropped, this frame's become the previous); `read(cursor, f)` calls `f(const T&)` for every event the `EventCursor` has not seen, oldest first, and moves it on. Events get increasing ids, so a reader that misses a frame still gets what is left, and buffers keep their capacity, so a steady-state frame allocates nothing.
  - `addEvents<T>(world)` inserts `Events<T>` once and registers it in the world's `EventRegistry`, and `updateEvents(world)` updates every registered type. A `Scene` does that at the start of every PreUpdate (`scene.addEvents<T>()`), so events sent anywhere in frame N, from Startup to Last, are readable through frame N+1.
  - In a schedule, `.sendsEvents<T>()` and `.readsEvents<T>()` declare the access (as `writesResource`/`readsResource` of `Events<T>`). `ctx.sendEvent(event)` sends; `ctx.readEvents<T>(f)` reads with the system's own cursor, which the schedule keeps per system and event type. Two readers each see every event once, whichever runs first.

## Systems and scheduling

```cpp
void movePlayer(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, transform, player] : ctx.view<scene::Transform, const Player>()) { ... }
}

level.systems().add(ecs::Phase::Update, "move_player", movePlayer)
    .reads<Player>().writes<scene::Transform>().readsResource<scene::Time>()
    .after("input_mapping");
```

- `ecs::Schedule` (`<teserra/ecs/schedule.hpp>`) holds systems grouped by **phase**: `Startup`, `PreUpdate`, `FixedUpdate`, `Update`, `PostUpdate`, `Extract` (render extraction), `Last`. The enum lives in `ecs` next to the Schedule; the scene layer and the App decide when each phase runs.
- A system is a plain callable, `std::function<void(SystemContext&)>`, with a name unique in the schedule. It allocates at registration only, never per frame, and a future script-defined system registers the same way.
- **Ordering:** within a phase, systems run in registration order, adjusted by `before(name)` / `after(name)`: a topological sort that always picks the earliest registered ready system, so unconstrained systems keep their order. `build()` returns an `Error` for a cycle (naming two systems on it: "Systems 'a' and 'b' form an ordering cycle in Update") and for a constraint on a system that is not in the same phase. `run()` builds when systems were added; a build error asserts, and with asserts off it is logged and the phase runs in registration order.
- **Declared access** is mandatory: `reads<T>()`, `writes<T>()` (implies reads), `readsResource<T>()`, `writesResource<T>()`. The system's `SystemContext` (`<teserra/ecs/system_context.hpp>`) checks every access in debug builds:
  - `view<const T>()` and excluded types need a read, `view<T>()` a write;
  - `resource<const T>()` needs a resource read, `resource<T>()` a write;
  - a failure asserts naming the system, the type and the missing declaration: "System 'move' reads Velocity without declaring it (.reads<Velocity>())".
  The declarations are kept in every build: they are the contract the parallel executor relies on. Systems run one by one on the main thread unless marked `.parallel()`, in which case non-conflicting ones run together on the App's job system ([threading.md: parallel systems](threading.md#parallel-systems), #355).
- **Sync points:** the Schedule owns one `Commands` for the World it runs. Every system of a phase records into `ctx.commands()`, and the buffer is applied after the phase, so structural changes never happen in the middle of one and every system of a phase sees the same entities.
- `FixedUpdate` runs zero or more times per frame from the fixed-step accumulator (platform `Clock` + engine loop); its commands apply after each step.
- Run conditions come later. Time and input are resources (`scene::Time`), not `SystemContext` members: the context lives in `ecs`, which cannot see scene or platform types.

## Scenes own worlds

- `scene::Scene` owns one `ecs::World`, one `ecs::Schedule`, and scene-level resources (in its World).
- `scene::SceneManager` (owned by `App`) holds the active scene and switches scenes **at frame boundaries** (never in the middle of a schedule).
- Today (`teserra_scene`, layer 5, iteration 10):
  - `Scene` owns its `ecs::World` and has `spawn()` and `add<T>()` shortcuts. Every scene's World has a `scene::Time` resource: `deltaSeconds()` (game time), `unscaledDeltaSeconds()` (real time), `fixedStepSeconds()`, and `elapsedSeconds()` and `frame()` while the scene was active ([game feel](#game-feel)).
  - `App::scenes()` creates scenes (unique names, stable references) and `App::run(scene)` activates one before the first frame.
  - `scenes().switchTo(other)` takes effect at the start of the next frame, wherever in a frame it is called.
  - **Enter and exit hooks** (#253): `Scene::onEnter(f)` and `Scene::onExit(f)` take a `void(Scene&)` that the SceneManager calls at that frame boundary: first the exit hook of the scene that stops being active, then the enter hook of the new one (the first scene of `App::run(scene)` gets its enter hook before the first frame). Neither scene runs during the hooks, so they build and clear content directly, without commands. `switchTo()` of the active scene runs both on it: a restart.
  - **`Scene::reset()`** returns a scene to how `create()` made it: `World::destroyAll()` destroys every entity, `Time` and the collision state start over, pending events of every type are dropped, and Startup runs again. The systems and the game's own resources stay. `onExit([](Scene& s) { s.reset(); })` plus `switchTo(level)` restarts a level in one call; the demo game's screens work this way.
  - `scenes().destroy(scene)` removes a scene that is neither active nor the target of a pending switch.
  - The App advances the active scene's `Time` once per frame, so each scene keeps its own play time.
  - `Scene::systems()` is the scene's Schedule, and `Scene::run(phase)` runs a phase on its world; Startup runs only the first time.
  - Each frame the App runs the active scene's phases, with the `AppCallbacks` next to them: frame boundary (switch with its exit and enter hooks; Startup the first frame a scene is active, and again after a reset) → events → `Time` advances → PreUpdate → FixedUpdate × steps → Update → PostUpdate → Extract → render → Last.
  - The module depends only on `core` and `ecs`, so the portable Linux build includes it.
  - **Transforms are 3D** (renderer.md, 3D readiness #1):
    - `scene::Transform` is `Vec3 position`, `Quat rotation`, `Vec3 scale`; `matrix()` is translate × rotate × scale.
    - 2D helpers work in the XY plane and keep z: `position2D` / `setPosition2D`, `rotation2D` / `setRotation2D` (radians, counter-clockwise around +Z, in (-π, π], ADR-0024), `scale2D` / `setScale2D`.
    - The transform system (`scene::transformSystem`, named `scene::kTransformSystemName` = `"teserra.transforms"`) runs in every scene's PostUpdate: it sets every `GlobalTransform` (`Mat4`) from its `Transform`, and gives entities without one a `GlobalTransform` with the right matrix through commands, so it exists after PostUpdate's sync point and is correct for Extract. Children follow their parents ([transform hierarchies](#transform-hierarchies)). Order gameplay systems that move things in PostUpdate with `.before(scene::kTransformSystemName)`.
    - `scene::updateGlobalTransforms(world)` does the same directly on a World, outside a Schedule.
  - **Input:** the App keeps a `platform::Input` resource in the active scene's World, inserted the first frame and set after the events of every frame. Systems read it with `.readsResource<platform::Input>()`.
  - **Rendering** (with the renderer; the portable build leaves these headers out, `OPTIONAL_DEPENDS renderer`):
    - `scene::Camera` is `renderer::Camera` used as a component, and `scene::SpriteRenderer` holds the fields of a `SpriteDrawItem` except the world matrix, plus `visible` (`<teserra/scene/render_components.hpp>`).
    - Every scene has a `scene::RenderExtraction` resource and the extraction system (`scene::kRenderExtractionSystemName` = `"teserra.render_extraction"`, Extract). It refills the resource's `FramePacket`: a view per entity with a `Camera` and a `GlobalTransform`, and a `SpriteDrawItem` per visible `SpriteRenderer` whose 3D bounds (`spriteBounds()`) intersect a view's bounds (`viewBounds()`, the frustum corners through `inverseViewProjection`). Culled sprites are counted in `culledSprites`. Nothing is extracted while `targetSize` is zero. With a chunk mesh cache (`chunkMeshes`, set by the App), it also adds the visible chunks of every `Tilemap` with a `TilemapRenderer`, rebuilding only changed ones ([renderer.md: tilemaps](renderer.md#tilemaps)); for that it writes `Tilemap` (dirty flags). With a `scene::PixelSnap` resource (#248) it draws pixel art on whole art pixels: each sprite moves so that its quad's bottom-left corner is on a multiple of `1 / pixelsPerUnit` (`snapSpriteToPixels()`), and orthographic cameras and tilemaps round their positions (`snapToPixels()`). Only the packet changes, so `Transform`s, collisions and game logic keep exact positions.
    - The App sets `targetSize` before Extract to the size of its renderer's scene target (the swapchain's size, or a fixed resolution: [renderer.md: render targets](renderer.md#render-targets)), and `renderer`, through which cameras with a `target` get their target's size; cameras whose target is missing are left out. Without a render callback, it renders the packet with `App::renderer()`, which the App creates with its device. With a render callback, `targetSize` is the swapchain's size and `renderer` is null.
    - A steady-state Extract allocates nothing (tested with 10 000 sprites), and so does a whole App frame of a rendered scene.
    - `Transform` describes its fields for the editor (`ComponentFields`).
- Engine-provided systems (transform propagation, render extraction, tilemap chunk updates) are added to every scene by the engine; games add their own.

### Collision

Simple, robust collision without a physics engine (`<teserra/scene/collision.hpp>`, #103):

- **`Collider { Vec2 size; Vec2 offset; }`**: an axis-aligned box in world units, centered on the entity's world position plus `offset`. Rotation and scale do not change it. `colliderBounds(collider, position)` gives its `Aabb`.
- **Against tiles:** `moveAgainstTiles(query, layer, isSolid, box, delta)` moves a box along x, then y. Each axis sweeps the whole path through `TilemapQuery::tilesOverlapping`, so no speed tunnels (tested at 50 tiles per frame). The box stops flush against the first solid tile ahead, and `MoveResult` says how far it moved and on which axes it hit. A box resting on a floor slides freely, and one that starts inside a wall can leave it. The map must not be rotated.
- **Out of tiles** (#480): `pushOutOfTiles(query, layer, isSolid, box, reach)` returns the shortest offset that leaves the box overlapping no solid tile, `{0, 0}` if it is free already, or nothing if there is none within `reach`. It is for tiles that appear over something, such as a door that closes or a wall raised at runtime; `moveAgainstTiles` lets a box leave such a tile but never pushes it out. Only offsets that rest flush past a tile's edge can be the shortest, so those are tried in pairs; it does not allocate. In `teserra_scene_bench "[collision]"`, 200 boxes under a new wall are the case to watch.
- **In one call** (#249, `<teserra/scene/tileset.hpp>`): `moveInTilemap(ctx, mapEntity, "walls", box, delta)` looks up the map's `Tilemap`, its layer by name and its `GlobalTransform`, and moves against the tiles its `TilemapRenderer`'s tileset marks solid. An overload takes the tileset, for maps that are not drawn. A map that is gone (a level being torn down) lets the box move freely; a misspelled layer, or no tileset to take, asserts. The system declares `reads<Tilemap>()`, `reads<GlobalTransform>()` and, without a tileset argument, `reads<TilemapRenderer>()`.
- **Between entities:** the collision system (`kCollisionSystemName` = `"teserra.collisions"`, PostUpdate after the transforms) finds overlapping pairs with a uniform grid (#390): each collider goes into the cells of `CollisionSettings::cellSize` (default 2 units, an optional resource) it covers, a counting sort groups them by cell when they cover a compact rectangle (a key sort otherwise), colliders of one cell are compared, and a pair sharing several cells is reported only in the cell of its intersection's lower-left corner. Colliders spanning more than 64 cells are tested against every other one. On 5,000 enemies and 200 bullets it is about twice as fast as the former sort and sweep along x (benchmarks/README.md). `queryBox()` and `queryRadius()` find the colliders in an area, filtered by a layer mask, from the same grid: what gameplay asks for targets, pickups and splash damage. It sends `CollisionStarted {a, b}` for new pairs and `CollisionEnded {a, b}` for pairs that stopped overlapping, including when an entity died or lost its collider (`a` has the lower id; `other(self)` gives the entity `self` collided with, #251). Boxes that only touch do not overlap. Colliders filter by **layers and masks** (#389): two overlap only if each one's `layer` bits meet the other's `mask` (`layersCollide()`); the defaults (layer 1, all mask bits) collide with everything, so enemies that should not push or hit each other get a layer their own mask leaves out. Every scene registers both event types; the pairs of the last update are in the `CollisionState` resource, and a steady-state update allocates nothing.
- **Debug drawing:** with the renderer, the `CollisionDebug` resource (off by default) makes `"teserra.collision_debug"` outline every collider in the scene's `DebugDrawList`, in another color while it overlaps something.

### Flow fields

Thousands of agents chasing one target around obstacles share one search instead of finding a path each (`scene/flow_field.hpp`):

- **`NavGrid`:** a rectangle of square cells, each free or blocked. `navGridFromTiles()` makes one from a tilemap layer: any tile blocks, or a predicate such as `Tileset::isSolid` decides. It is in the portable part of the module: no renderer.
- **`FlowField::build()`:** Dijkstra from one or more goal cells with a bucket per cost (10 a straight step, 14 a diagonal one, plus the entered cell's `NavGrid::extraCost()`), so the search is linear in the cells. A diagonal step needs both cells beside it free: no way cuts a corner. Then each cell's direction is its cheapest neighbor, computed on the job system's workers when one is given. Walled-off cells are `kUnreachable`; a blocked cell points out to a free neighbor, so an agent pushed into a wall leaves it.
- **`sample(position)`:** the directions of the four nearest cells, blended, as a unit vector. It only reads, so a parallel system can call it from every worker.
- **`AsyncFlowField`:** rebuilds when the goal enters another cell or the grid changes (`NavGrid::revision()`), on a worker, while agents keep reading the previous field. Only the first field is built on the calling thread.
- **Debugging:** `drawFlowField()` (`scene/flow_field_debug.hpp`) draws arrows colored by distance and outlines the walls.

The field leads a point: an agent with a size moves with `moveAgainstTiles()` and slides along what it clips. Agents are not obstacles to the field; a crowd keeps them apart and prices where they stand.

### Path finding

`<teserra/scene/path_finder.hpp>` (#634, part of #586). A flow field gives many agents one goal; `PathFinder` gives one agent its own way. `find(grid, from, to, waypoints)` is an A* search of a `NavGrid` with the flow field's costs (10 for a straight step, 14 for a diagonal one, plus the extra cost of the cell entered, and no way cuts a corner), so a path costs exactly what `FlowField::cost()` says; a test checks this on forty random mazes. The waypoints are world positions without the start, ending at `to` itself, or at the nearest free cell within two cells when the goal is blocked. The guess to the goal is the octile distance, which the extra costs never make too high, and of equal estimates the cell nearer the goal goes first.

- **Smoothing** (`PathOptions::smooth`, on by default) keeps a waypoint only where the straight line to the next one is blocked, using `lineOfSight()`: a segment walk (Amanatides and Woo) that needs every cell the segment touches free, and, for a segment through the corner of four cells, the two cells beside it free, like a diagonal step. The search pays the same either way (`lastCost()`).
- **Memory.** The open list and the per-cell arrays are kept in the `PathFinder`, with a stamp per search instead of clearing, so searches on a grid of the same size allocate nothing. One `PathFinder` per system or thread. `PathOptions::maxExpanded` stops a search that would take too long.
- **Not yet** (next slices of #586): navigation meshes, a `NavAgent` component that follows a path with avoidance, updating a path when the grid changes, and searches on the job system.

### Crowds

A horde following one field walks into one pile. `scene::CrowdGrid` (`scene/crowd.hpp`, #459) makes it move like a flock; it is a plain object, in the portable part of the module, that the game fills and asks:

- **The grid:** `clear()`, `add()` every body (position, radius, velocity), `build()`: a counting sort into cells over the rectangle the bodies cover, with larger cells where they are far apart. It keeps its memory, so a steady crowd allocates nothing. Queries only read, so a `parallelFor` over the bodies is safe.
- **Capped neighbors:** `forNeighbors()` looks at no more bodies than asked, the cell of the point first. Where a cell holds more, which of them depends on who asks, so a packed cell is not seen only through the same few. This is what keeps a packed horde as cheap per body as a loose one, unlike a radius query, which returns every body.
- **Apart:** `separation(index)` is how far a body should move to stop overlapping, the larger neighbor giving way less. Move by it as by any other movement (`moveAgainstTiles()`), so the push cannot put a body into a wall.
- **Flocking:** `steer(index, desired)` weighs the way asked for (the field's) with separation, alignment and cohesion (`CrowdSteering`). Its length is at most 1.
- **Another way when one is full:** `applyCongestion(navGrid)` charges every nav cell for the bodies in it (`CrowdCongestion`), so the next `FlowField` sends part of the crowd around where that is cheaper than through. The grid's revision changes only when a cost does, and `AsyncFlowField` rebuilds on that; a few times a second is enough.
- **Around the target:** `ringTarget(target, radius, index)` gives each agent its own point of a ring, for the last stretch where the field would lead all of them to one cell.
- **Debugging:** `drawCrowdDensity()` (`scene/crowd_debug.hpp`) outlines the occupied cells, from blue to red by how full they are.

5,000 bodies in a pile on the reference machine: the grid is built in 0.15 ms, separation and steering of all take 1.56 ms on one thread and 0.23 ms on the job system, and pricing a 64 × 64 nav grid takes 0.05 ms ([benchmarks](../../benchmarks/README.md)). This is steering, not physics: bodies in a dense pile still overlap a little.


A weapon in a hand, a turret on a ship: `<teserra/scene/hierarchy.hpp>` (#98).

- **`Parent { Entity entity; }`** is the truth. A child's `Transform` is relative to its parent's world matrix; changing `Parent::entity` reparents. `setParent(world, child, parent)` sets it and asserts that both are alive and that no cycle forms. `removeParent(world, child)` detaches. In systems, `commands().add<Parent>(child, Parent{parent})` works too.
- **`Children { std::vector<Entity> entities; }`** is derived: `setParent()` and `removeParent()` update it at once, and the transform system makes it follow the `Parent` components every PostUpdate. Read it, do not write it.
- **Propagation** happens in the transform system, with full 3D matrices (3D readiness #1):
  - roots get their local matrix;
  - children are sorted by depth (walking up their `Parent` chain, at most `kMaxHierarchyDepth` = 1024 levels, deeper is a cycle and asserts) and get `parent world × local`, so every parent is done before its children whatever the storage order;
  - a parent whose `GlobalTransform` is still a pending command is computed from its chain of local transforms;
  - an entity without a `Transform` in the middle of a chain counts as identity.
- **Destruction:** an entity whose parent, or any ancestor, is no longer alive is destroyed through commands. Destroying a parent (directly or through commands) destroys its whole subtree at the next PostUpdate's sync point.
- **Memory:** the system's scratch (`TransformHierarchyScratch`) is a resource of every scene, so a steady-state PostUpdate allocates nothing. `SystemContext::tryGet<T>(entity)`, `has<T>(entity)` (tags included, #247) and `isAlive(entity)` give systems checked random access, such as a child reading its parent or a collision reader testing the other entity for a tag.

### Tweens

Pops, slides and fades are data, not callbacks (#428, `<teserra/scene/tween.hpp>`), so a crowd can tween at once and a scene can be saved or inspected mid-motion.

- **`Tween`** is one component with up to four `TweenTrack`s (a fixed array: no allocation). A track moves one target of its entity (position, scale, rotation around Z, sprite tint or text color) from `from` to `to` over `duration` seconds, after an optional `delay` during which the property holds `from`. `add()` replaces the track of the same target, so restarting a pop never stacks.
- **Easing** is `teserra::Ease` and `ease(curve, t)` (`<teserra/core/easing.hpp>`): linear and the sine, quad, cubic, quart, expo, back, elastic and bounce curves of easings.net, each in, out and in-out. Pure functions of core, so anything can use them.
- **Modes:** once (writes `to`, sends `TweenFinished {entity, target}` once and frees the slot; the component stays), loop and ping-pong. A step longer than the duration lands where it should.
- **The system** (`teserra.tween`, Update, on the scene's `Time`) is added to every scene before the game's systems, declares its access (`Tween`, `Transform`, `SpriteRenderer`, `Text`) and so runs in the parallel schedule. 10,000 one-track tweens take about 0.37 ms a frame in Release on the reference machine.

### Game feel

Hits land with three small primitives (#429):

- **Game time.** `Time::setTimeScale()` slows or stops game time and `hitStop(seconds)` freezes it for a moment of real time; `deltaSeconds()` and `elapsedSeconds()` are game time, `unscaledDeltaSeconds()` stays real. Tweens, sprite animations, particles and `FixedUpdate` steps follow game time. Menus and UI use the unscaled delta (`TweenTrack::unscaled` for their tweens). `AppCallbacks::update` receives the real delta, as before.
- **Camera shake.** A `CameraShake` next to a `Camera` holds a trauma from 0 to 1 that decays on real time, so it keeps shaking through a hit-stop. Offset and roll are trauma² times seeded value noise (`shakeOffset()`, pure and deterministic). Render extraction moves only the view; the camera's `Transform` is the game's.
- **Camera follow** (#617). A `CameraFollow` on a camera entity moves its `Transform` (x and y; z stays the game's) toward a `target` entity in PostUpdate, before the transform pass, so the camera shows the same frame as its target. It runs on game time (`Time::deltaSeconds()`), so a pause or a hit-stop holds the camera, and a null or dead target leaves it where it is; the first frame jumps to the target. The smoothing is a critically damped spring solved exactly (`smoothDamp()`), so the path is the same at 30 and at 144 FPS; `smoothTime` 0 snaps. `deadZone` is the half size of a box in which the target moves without moving the camera (`applyDeadZone()`), `offset` places the target in the view, and `lookAhead` moves the camera ahead of a moving target, in the direction it moves, building up and fading over `lookAheadSmoothTime`. A target without a `Parent` is read from its `Transform`; a child's `GlobalTransform` is one frame late.
- **Camera limits** (#617). A `CameraLimits` (a world rectangle) next to a `Camera` keeps its view inside the rectangle (`limitView()`), whatever the aspect ratio and zoom: render extraction applies it, where the view's size is known, and moves only the view like shake does, so the camera's `Transform` keeps the unclamped position and the camera waits at an edge until its goal is back inside. A view larger than the rectangle on an axis is centered on it. Orthographic cameras only.
- **Camera zoom** (#618). A `CameraZoom` next to a `Camera` with an orthographic projection shows the camera's `height` divided by its `zoom` (2 shows half the height, everything twice as large). The zoom moves toward the game's goal on game time, in PostUpdate, on a critically damped spring over the logarithm of the zoom (`smoothZoom()`), so zooming in and out by the same factor feel the same and nothing overshoots; `min` and `max` keep both the goal and the zoom shown inside their limits (`clampZoom()`). With `wholePixels` and a `PixelSnap` in the scene, render extraction rounds the screen pixels of a texel to a whole number, at least 1 (`zoomedHeight()`), so pixel art stays crisp and the zoom moves in steps. Extraction applies it where the size of the view is known and leaves the `Camera` component as the game set it; `CameraLimits` then use the zoomed view.
- **Parallax layers** (#618). A `ParallaxLayer` on a root entity (a layer of sprites, or a tilemap, as its children) scrolls on the screen by `factor` times the camera's movement per axis: 0.5 moves at half the camera's speed, 1 is an ordinary part of the world and 0 stays where it is on the screen. `parallaxSystem` (PostUpdate, after the follow and the zoom, before the transform pass) writes the entity's x and y from `parallaxPosition()`, a pure function of the view's center, and leaves z to the game, so it still orders the layers. The view is the one that is drawn: the camera's position after its zoom and `CameraLimits` (not its shake), so a layer stops at the edge of a level with the camera; the size of the view is the previous frame's, so in the very first frame of an App, and in a run without a render target, the limits do not apply. With `repeat` (the size of the repeating part of the picture, per axis) the entity is moved by whole repeats until it is within half a repeat of the view's center, which looks exactly the same: the picture has to cover the view plus half a repeat to each side, and then never shows a gap.
- **Camera transitions** (#618). A `CameraTransition` on a camera eases it from where it is to a `position` (x and y of its `Transform`) and a `zoom` (its `CameraZoom`) over `duration` seconds along an `Ease`, for a cutscene or a change of room. The zoom is blended on a logarithmic scale (`blendZoom()`), so 1 to 4 looks as steady as 4 to 1, and stays between the zoom's limits; the zoom's goal and the zoom shown move together, so its spring does not lag behind. While a transition runs the camera's `CameraFollow` rests, and when it ends (`CameraTransitionFinished {camera}`, once) the follow takes over from where the camera is. It runs on game time, or on real time with `unscaled`; a new `CameraTransition` replaces the old one and starts from where the camera is. Switching between cameras is a `CameraBlend`.
- **Camera blends** (#618). A `CameraBlend` on the camera that is drawn (the output, the only entity with a `Camera`) switches the view from one shot to another. A shot is a plain entity with a `Transform` (x and y) and, if it has a zoom, a `CameraZoom`; it has no `Camera`, so it is not drawn, and it can have a `CameraFollow` and `CameraZoom` of its own to move by itself. Shots are not `Disabled` entities: those are left out of every system, so a disabled shot would not follow anything, and two `Camera` entities would draw two full-screen views, and leave the parallax layers to the first camera they find. `cameraBlendSystem` (PostUpdate, after the follow, the zoom and the transitions, before the parallax and the transform pass) reads the pose of `from` and `to` every frame and puts the output at `from * (1 - p) + to * p` along an `Ease` over `duration` seconds, with the zoom blended on a logarithmic scale (`blendZoom()`) and held between the output's `min` and `max`. The zoom is only blended when the output and `to` both have a `CameraZoom`. With a null `from` the blend starts from where the output is, so assigning a new `CameraBlend` to an output that is on its way (`get<CameraBlend>(output) = ...`; adding a second one asserts) continues from the current pose without a jump, while a `from` that is not where the output is cuts to it first. After it arrives (`CameraBlendFinished {camera, to}`, once) the output keeps copying the pose of `to` every frame, which is what makes it a switch, until the `CameraBlend` is removed; the output's own `CameraFollow` rests as long as it has one. On an output with a `CameraTransition` too, the blend runs after it and wins. A `to` that is gone, has no `Transform` or is the output itself ends the blend at once, and the output stays where it is. It runs on game time, or on real time with `unscaled`. Rotation is not blended.
- **Screen and world through the views** (#618). `RenderExtraction::viewCameras` names the camera of each view of the frame, so `viewPointToWorld(extraction, pixel)` (`<teserra/scene/view_queries.hpp>`) finds the view that shows a pixel of the main target and the world point there on the z = 0 plane (a ray from the near to the far plane, so it also works for a perspective camera), with the camera, for split-screen and for a minimap inset: where views overlap the one that renders last wins (highest `order`, then the later one). `worldToViewPoint(extraction, camera, world)` is the way back, in pixels of the whole target. Views that render into a target of their own are left out, and both read the views of the last Extract, so before the first one they find nothing.
- **Flash.** `SpriteRenderer::flash` turns a sprite toward a color, white for a hit ([renderer.md](renderer.md#sprite-batcher)).

## Timers

`<teserra/scene/timers.hpp>` (#639, part of #606). A `Timers` component keeps up to eight timers, numbered by the game, on its entity: `start(id, seconds, {.repeat, .unscaled})` starts or restarts one, `stop()`, `pause()`, `remaining()` and `progress()` read them. `timerSystem()` counts them down in Update, first, so the game's Update systems see this frame's events: a one-shot timer sends one `TimerFinished{entity, id}` and goes, a repeating one sends one per period (a long frame that spans several sends several, up to 64, and keeps what it overran by). Game-time timers stop while the game is paused; `unscaled` ones count real time. The timers belong to the entity, so a destroyed entity sends nothing. `Cooldown` is a plain value (`trigger()`, `ready()`, `update(dt)`, `progress()`) for weapons and abilities where an ECS component would be too much. State machines, behavior trees and dialogue are the next slices of #606.

## State machines

`<teserra/scene/state_machine.hpp>` (#680, part of #606). A finite state machine is data and plain functions: a shared `StateMachineDef` lists the states (each with an `onEnter`, `onUpdate` and `onExit` function, any of them nullptr) and the transitions between them (from a state or from `kAnyState`, to a state, with a condition function), and an entity has a small `StateMachine` component that points at the definition and knows the state it is in and how long (`timeInState()`). Callbacks and conditions take a `StateContext` (the system's access to the world, the entity, the machine and the frame's game-time delta) and are plain function pointers, so there is no captured state to dangle: the machine ends with its entity, and a callback that destroys its entity does it through `commands()` like any system.

- **Running it.** `stateMachineSystem` is not registered by the scene, since only the game knows what its callbacks touch: add it with that access, `level.systems().add(Phase::Update, "enemy_ai", stateMachineSystem).writes<StateMachine>().writes<Transform>().readsResource<Time>().sendsEvents<StateChanged>()`. Each frame, per machine: the first frame enters state 0 (or the `initial` state given to the constructor); then the transitions of the current state are tested in the order they were added, then the any-state ones (skipped when they lead to the state the machine is in, so "on alarm go to idle" does not restart idle every frame), and the first true one is taken (exit, enter, time back to 0, a `StateChanged` event). This repeats up to `kMaxStateChangesPerFrame` (8) times in a frame, so a chain of immediate transitions finishes in one frame and two states that lead to each other cannot spin. Then the update of the state it ends in runs and the frame is added to `timeInState()`.
- **Asking for a state.** `machine.request(state)` from a callback or a game system makes the next evaluation enter that state before any condition is tested; asking for the state it is in starts it over; an id that is no state is ignored with a warning.
- **A debug view.** `stateName()` is the current state's name, for the entity inspector or an overlay; the system's profiler zone is `teserra.state_machines`.
- **Not yet:** a data file for a definition (functions are named in code), saving a machine in a scene file, behavior trees (#681) and dialogue (#682).

## Behavior trees

`<teserra/scene/behavior_tree.hpp>` (#681, part of #606). An agent decides what to do from a tree of composites, decorators and leaf functions, with a `Blackboard` of what it knows. Like the state machines the tree is shared data (a `BehaviorTreeDef` made once with a `BehaviorTreeBuilder`) and the leaves are plain functions of a `BtContext` (the system's access, the entity, the blackboard, the frame's delta), so an agent is a `BehaviorTree` component that ends with its entity and holds no call that can dangle. `behaviorTreeSystem` is not registered by the scene: a game adds it with the access its tasks use, as for the state machines.

- **Nodes.** `action(fn)` returns `Success`, `Failure` or `Running`; `condition(fn)` is a yes or no; `sequence` and `selector` run their children in order (a sequence fails at the first failure, a selector succeeds at the first success) and remember the child they are on while it runs, so `sequence({wait(2), shoot})` waits once; `reactiveSequence` and `reactiveSelector` start from the first child every tick, so their conditions are tested again (a chase stops the moment the player is out of reach); `parallel` ticks all its children (`AllSucceed` or `AnySucceeds`, up to 32 children); `utility({{score, action}, ...})` runs the choice with the best score above 0 and keeps it while it runs; `inverter`, `repeater(child, count)` (0 for ever; fails with its child) and `cooldown(child, seconds)` (fails for the seconds after its child ends, counted on the agent's own time, so it goes on while another branch is run) are the decorators; `wait(seconds)` is Running, then Success.
- **Blackboard.** Sixteen keys of the game's own numbers (an enum is fine), each holding a `bool`, `i32`, `f32`, `Vec2` or `Entity`; `set`, `get<T>` (empty for a key that is not set or holds another type), `getOr`, `erase`. A game system writes what an agent senses, the leaves read it and write their results.
- **Dropping.** A node a tick does not reach is forgotten (its running flag, its count), so a branch that is no longer chosen does not stay "running"; `runningNodes()` lists the nodes that ran at the end of the last tick for a debug view, and `reset()` forgets everything. No leaf is called when a branch is dropped: a task that holds something (a reserved slot) frees it on its own next call or in the blackboard.
- **Cost.** A tick is a walk of the tree with no allocation after the first (the per-node memory is sized once). A scene of 500 agents with a five-node tree ticks in well under a millisecond in a release build; the test asserts only a loose bound.
- **From JSON** (`<teserra/scene/behavior_tree_file.hpp>`). A designer edits the tree and the game supplies the functions: `parseBehaviorTree(json, registry)` reads `{"version": 1, "root": {...}}` where a node is `{"type": "selector", "children": [...]}` (also `sequence`, `reactiveSequence`, `reactiveSelector` and `parallel` with a `"policy"` of `allSucceed` or `anySucceeds`), `utility` with children `{"score": name, "node": node}`, `inverter`, `repeater` (a whole `"count"`, missing for ever) and `cooldown` (`"seconds"`) with a `"child"`, `wait` (`"seconds"`), and the leaves `condition` and `action` with a `"name"` that a `BehaviorRegistry` (`addAction`, `addCondition`, `addScore`) maps to a function. A bad file is refused with the path of the node, such as `root.children[1].child`: an unknown type or leaf name, a wrong member, no children, more than 32 in a parallel, nesting past 64 levels. The builder takes lists that are not known at compile time too (`composite(type, span)`, `utility(span)`).
- **Not yet:** a debug window with the running node, and ticking many agents on the job system.

## Variables

`<teserra/scene/variables.hpp>` (#682, part of #606). A `Variables` is the quest flags, counters and names a game keeps by string: each is a `bool`, `i32`, `f32` or `std::string` (`set`, `get<T>`, `getOr`, `number()` for either numeric type, `erase`, `forEach` in name order). `compareVariable(vars, name, op, value)` is the check a data file writes as `{"var": "gold", "op": ">=", "value": 10}`: numbers compare as numbers across `i32` and `f32`, booleans with `==` and `!=` only, strings in byte order, and a variable that is not set or of another type fails every operator but `!=`. `interpolate(text, vars)` puts `{name}` values into a string (`{{` and `}}` are braces; an unknown name stays as written). `<teserra/scene/variables_file.hpp>` saves and loads them through `user://` with the SaveData machinery (`saveVariables`, `loadVariables`; version 1, `{"variables": {...}}`, types from the JSON type, a float with no fraction may come back as an integer, a first run, a corrupt file and another version leave the variables as they were).

## Dialogue

`<teserra/scene/dialogue.hpp>` (#682, part of #606). A conversation is a JSON file of nodes (`"version": 1`, a `"start"` and `"nodes"` by id), and a `DialogueRunner` walks it with no idea of a screen: a UI shows `state()` and calls `advance()` or `choose(i)`.

- **Nodes.** `line` (a speaker, a text with `{variable}` in it, an optional `next`; no `next` ends the conversation), `choice` (a list of options, each with a text, a `next` and an optional `if` condition; the ones whose condition fails are not shown), `set` (`"var"` with a `"value"`, or `"add"` of a number to it) and `branch` (an `if` condition with `then` and `else`), and `end`. Conditions are a comparison or `all`, `any` and `not` of others.
- **Running.** `start(variables)` and then each `advance()` or `choose()` run the sets and branches they pass and stop at the next line or choice, or at the end; the state has the speaker, the interpolated text or the visible choices (with the option each is, so the UI can show them in any order), and the node for a debug view. A loop of only sets and branches ends after 1000 steps, and a choice with no option that can be taken ends the conversation, both with a warning. `DialogueDef::parse()` refuses a file with an unknown node type, a `next` that names no node, a missing start or a malformed condition, naming the node.
- **Not yet:** a UI component that types the text out (with #592), a debug window of the variables and the running conversation, and an example conversation (#682 stays open for them); dialogue files as assets that reload.

## Localization

`<teserra/scene/localization.hpp>` (#688, part of #594). The text of a game in several languages, picked by key. A language is a JSON table (`{"version": 1, "language": "fr", "strings": {...}}`: one file per language, since the engine reads JSON everywhere and a CSV does not hold plurals), a `Localizer` holds the tables and the language in use, and `translate(key, args)` gives the text with the `{name}` placeholders of a `Variables` filled in (the same `interpolate()` that dialogue uses).

- **Plurals.** A string is text, or an object of forms (`"items": {"one": "{count} item", "other": "{count} items"}`, with `other` required). `translate(key, count)` picks the form that the count takes in the language (`pluralCategory(language, count)`, the Unicode CLDR categories zero, one, two, few, many and other) and sets `{count}`: English and most European languages have one and other; French and Portuguese call 0 and 1 one; Russian, Ukrainian and Belarusian one, few and many; Polish one, few and many; Czech and Slovak one, few and other; Arabic all six; Japanese, Chinese, Korean, Vietnamese, Thai, Indonesian and Malay only other. A form the entry lacks is its `other`; plain text ignores the count. A code is read by its part before `-` or `_`, so `pt-BR` follows `pt`.
- **Missing keys.** A key that the language lacks falls back to the fallback language (`setFallback`), then to the key itself, and is reported once in the log. `missingKeys(language, reference)` lists what a language lacks against a reference, sorted, which a test turns into a failure: `CHECK(text.missingKeys("fr", "en").empty())`.
- **Changes.** `revision()` changes with the language, the fallback and the tables, so what shows text can refresh when it does. Adding a table of a language replaces the old one; a refused table adds nothing.
- **Texts that follow the language** (#689). `<teserra/scene/localized_text.hpp>`: an entity with a `Text` and a `LocalizedText {key, count, arguments}` shows the translation of the key, and `localizedTextSystem` (PostUpdate, before the transforms) shows it again when the Localizer's `revision()` changed or the component did (`setKey`, `setCount`, `setArgument`); a `Text` set by hand is left until then. The scene's `LocalizationContext` resource names the Localizer, which the App sets to its own every frame: `AppConfig::languageFiles` (such as `assets://lang/en.json`; a file that cannot be read or is not a table is logged and skipped), `language` and `fallbackLanguage` set it up, `App::localizer()` is the handle, and the console variable `game.language` (flagged saved, so `consoleConfigFile` keeps the player's choice) switches it while the game runs: the variable wins when it changed, else a change through `localizer().setLanguage()` shows in the variable. `LocalizedText` is not saved in scene files yet.
- **Formatting by language** (#703). `formatInteger`, `formatNumber(language, value, decimals)`, `formatList`, `formatDate` and `formatTime` (also as `Localizer` methods for the language in use) write what players read in their own way: 1,234,567.5 in English, 1.234.567,5 in German, 1 234 567,5 in French (narrow no-break spaces) and Russian (no-break spaces); "red, green, and blue" in English, "red, green und blue" in German, "red, green et blue" in French, `a、b、c` in Japanese; 12/4/2026 and 3:05 PM in English, 04.12.2026 and 15:05 in German, 2026/12/4 in Japanese. Numbers round to the places and a negative that rounds to zero has no sign; an unknown language follows English; a time or a month out of range wraps. The rules cover the languages above and the usual European and East Asian ones, by the part of the code before `-`, so `en-GB` reads as `en`.
- **Not yet:** a demo that switches between three languages (it needs a font with their characters, with #690), font fallback chains (#690), and language tables that reload.

## Property animation

`<teserra/scene/property_animation.hpp>` (#695, part of #589). A clip animates fields of the components of its own entity by name, from data: `Transform.position`, `SpriteRenderer.tint`, a field of a game's own component. The component metadata of the scene schema (`TESERRA_FIELDS`) says where a field is in its component and what it is, so the engine knows nothing of the component. Fields of type `f32`, `Vec2`, `Vec3`, `Vec4` and `Color` can be animated.

- **A clip.** `{"version": 1, "duration": 2.0, "loop": true, "tracks": [{"target": "Transform.position", "keys": [{"t": 0, "v": [0, 0, 0], "ease": "QuadOut"}, {"t": 1, "v": [4, 2, 0]}]}]}`: a track has a `Component.field` target and keys in strictly increasing time, each with a value (a number or an array as long as the field) and the easing curve to the next key (an `Ease` name, Linear when missing). Before the first key a track holds the first value, after the last key the last one. `duration` may be longer than the last key and defaults to it. `parsePropertyClip(json, schema)` resolves every target against the schema when it reads the clip (the component's place in the schema, the field's byte offset and type), and refuses a bad clip with the track and key named: a target that is not `Component.field`, a component or a field that does not exist, a field of another type, no keys, keys that do not increase, a value of the wrong size, an unknown ease, a duration shorter than the last key.
- **A player.** `AnimationPlayer {clip, time, speed, playing}` on the entity (`play()`, `pause()`, `resume()`, `seek()`; a negative speed plays backwards). The scene's `propertyAnimationSystem` (Update, alone on the main thread, since it writes fields of any component) advances the time by the scene's game time, wraps it for a clip that loops and stops at the end otherwise, sending `ClipFinished {entity}` once, and writes the sampled values with a `memcpy` into the component, skipping one the entity lacks. A paused player shows a `seek()` and nothing else. Sampling allocates nothing.
- **The schema.** The system reads fields through the scene's `AnimationContext` resource, which the App points at `App::sceneSchema()` (a game adds its own components there); without one no clip plays. A clip is resolved against one schema and played with it.
- **Events** (#696). A clip has `"events": [{"t": 0.2, "name": "footstep"}]`, sorted by time (an event after the last key stretches the duration), and the system sends an `AnimationEvent {entity, name}` each time the clip passes one: once per pass, with a long frame or a high speed (five loops in a frame send five), across the loop point, backwards, and the event at time 0 once when the clip starts (`play()` starts it again). A clip that does not loop sends its last events and then nothing. A burst is capped at 64 passes of an event in a frame.
- **Clip files.** `ClipFile` is the text of a `*.clip.json` as an asset (registered with the other scene loaders; it reloads in place when the file changes and keeps the old text for a file that is not JSON). An `AnimationPlayer` with a `source` asset reads it against the schema when it is ready and again when its `version()` changes, keeping the time, so editing a clip while the game runs shows the new motion; a file that is JSON but not a good clip is logged and leaves the clip that plays.
- **Not yet:** blending between clips (the state machines of #697 bring a blend time), and an `AnimationPlayer` in scene files.

## Animator

`<teserra/scene/animator.hpp>` (#697, part of #589). An animation state machine switches a character between clips by parameters the game sets, with a blend between them. The states and transitions are an `AnimatorDef` shared by the characters that have it (code-built, like `StateMachineDef`); an entity has an `Animator {def, parameters, state}` and an `AnimationPlayer` that plays what the animator picks.

- **States and transitions.** `addState(name, clip, speed)` (the first is the one an animator starts in; the speed multiplies the player's in that state) and `addTransition(from, to, conditions, options)`, from a state or `kAnyAnimatorState`. A condition is a parameter, a `CompareOp` and a value, tested with `compareVariable()` against the animator's `Variables` (booleans, integers, floats and strings, so `speed > 0.1` is a transition on a number); all conditions of a transition must hold, none always holds. The transitions of the current state are tested in the order they were added, then the any-state ones (skipped when they lead to the state it is in); the first that applies is taken. A *trigger* is a condition with `consume = true`: the boolean parameter is reset to false when its transition is taken. `waitForEnd` holds a transition until the clip that plays ended (for a one-shot such as an attack that returns to idle; never for a clip that loops), which the animator sees in the frame after the player stopped.
- **Blends.** `TransitionOptions::blendSeconds` fades from the clip that plays into the next: `AnimationPlayer::crossfadeTo(clip, seconds)` keeps the old clip going at its own pace and mixes the new one in over it (`PropertyClip::apply` takes a weight, so a track moves that share of the way from what the field holds to the clip's value); 0 switches at once. A game can call `crossfadeTo` itself without an animator.
- **Running it.** `animatorSystem` (Update, before the property animation system, registered by the scene) enters the first state, tests the transitions, starts the next state's clip on the player and sends `AnimatorStateChanged {entity, from, to}`. The clip events of a state go off as in any clip, so "the blow lands at 0.2 s of the attack" is data. An animator without a definition or without an `AnimationPlayer` does nothing.
- **Not yet:** an animator controller as a JSON file, parameters that play a clip by a blend tree, skeletal animation, and the character demo with sprites (the test drives idle, run and attack with their events).

## UI containers

`UiContainer` and `UiLayoutItem` in `<teserra/scene/ui.hpp>` (#708, part of #592). A UI entity with a `UiContainer` places its UI children (the `UiRect`s that are its children, in the order of its `Children`) instead of their own anchors, in the layout system that already runs in PostUpdate. A child keeps its `size` as the size it wants, its `position` becomes a nudge from the place the container gives it, and a hidden child (`visible = false`) takes no room.

- **Kinds.** `Vertical` (one column, the first child at the top, y being up), `Horizontal` (one row, the first at the left) and `Grid` (`columns` cells of equal width, rows as tall as their tallest child, first child at the top left). `spacing` is the gap between children or cells and `padding` (left, bottom, right, top) the room kept free inside.
- **Sizing.** Along the layout direction a child gets its own size, and the room left over goes to the children with a `UiLayoutItem {grow}` in proportion to it (grow 2 gets twice as much as grow 1); with no growing child, `main` puts the children at the start, the middle or the end. Across it, `cross` is `Stretch` (the default: fill the container), or the child's own size placed at the start, middle or end; in a grid it places the child in its cell.
- **Nesting and cost.** Containers nest (a child can have a `UiContainer` of its own, and gets its cell as its rect); each container is laid out once a frame when its first child comes up in the depth-ordered pass, in working memory that the layout keeps, so a steady frame allocates nothing. Both components are saved in scene files.
- **Text input** (#714). `UiTextInput {text, cursor, anchor, maxChars, placeholder}` on a UI button is a line the player types in. While it has the focus, `uiTextInputSystem` (PreUpdate, after the widget system) edits it with what the keyboard did that frame (`UiScreen::edit`, a `UiTextEdit`): typed text replaces the selection or goes in at the caret, backspace and delete remove the selection or one code point, left and right move the caret by a code point (a selection collapses to its low or high end; shift extends it), home and end go to the ends, select all, copy, cut and paste work through the screen (`UiScreen::copied` out, `edit.pasteText` in). Indices are byte offsets on UTF-8 code point boundaries, `maxChars` counts code points and cuts an insertion at a whole one. `UiTextChanged {entity}` is sent when the text changed (not when the caret moved) and `UiTextSubmitted {entity}` on Enter. The entity's `Text` shows the text, or the placeholder while the field is empty and not focused, and left and right move the caret, not the focus, in a focused field. The App feeds it: `fillUiTextEdit()` reads the typed text, the editing keys (with a repeat of 0.03 s after a hold of 0.4 s) and Ctrl+A, C, X and V from the keyboard, reads the window's clipboard only when a paste is asked for, and writes what a copy or cut wants to the clipboard after the frame. The caret and the selection are data (`cursor`, `anchor`); drawing them is the game's or a theme's job. Saved in scene files: the text, `maxChars` and the placeholder.
- **Tabs** (#716). Tabs are built from the toggles: a tab button is a button with a `UiToggle`, a `UiToggleGroup` (the id of the tab bar, so exactly one tab is on) and a `UiTabIndex {index}`; a page is a UI element with a `UiTabPanel {group, index}`, and `uiTabSystem` (PreUpdate, after the widget system) sets its `UiRect::visible` to whether the tab of that group and index is on, so the page shows in the frame of the click and its children go with it. A panel whose bar has no tab on is hidden. The tabs work with the mouse, keyboard and gamepad as any button does, and the components are saved in scene files.
- **Not yet:** a wrap layout, scrolling, min and max sizes, a size that comes from the children (a container that fits its content), and the widgets of #592 that build on them.
- **Toggles** (#710). `UiToggle {on, onColor}` on a UI button makes a checkbox or a toggle: each click or confirm of the button flips it and sends `UiToggled {entity, on}` once; while on the sprite is tinted by the button's state color multiplied by `onColor` (a checkbox shows a mark with it, or with a child). A `UiToggleGroup {group}` with the same non-zero id on several toggles makes them radio buttons: turning one on turns the others of the group off (each sends its own `UiToggled`), and a click on the one that is on does nothing, so exactly one stays on. They work with the mouse, the keyboard and the gamepad like any button (focus and confirm), and are saved in scene files.

## Accessibility

`<teserra/scene/accessibility.hpp>` (#637, part of #610). `AccessibilitySettings` is a resource of every scene with the share of the engine's own effects a player gets: `shake` (the share of `CameraShake` that moves the view), `flash` (the share of a sprite's `flash`) and `lensEffects` (chromatic aberration, and distortion with its shockwaves and heat haze). The defaults change nothing; `reducedMotion()` is no shake, flashes at a quarter and no lens effects. It is applied where the frame is extracted, on the packet and not on the game's components, so no game system has to know about it and the game's own values stay as they were. `App::accessibility()` owns the settings and copies them into each scene every frame; the console variables `access.shake`, `access.flash` and `access.lens` change them, so an options screen, a config file (`--set access.shake=0`) and a player at the console all reach the same place. Colorblind modes, UI scale and captions are the next slices of #610.

## Scene files

`<teserra/scene/scene_file.hpp>`, [ADR-0034](../adr/0034-scene-file-format.md), #661 (part of #582).

- **The file.** One JSON object: `{"version": 1, "entities": [...]}`. An entity is `{"id": "9f2c...", "components": {"Transform": {"position": [0, 1, 0]}}}`: a **stable id** and its components by registered name (`TESERRA_COMPONENT`), each with the fields of its `ComponentFields` (`TESERRA_FIELDS`) in the order they are listed. The file is indented, one member of an object per line and the numbers of a vector on one, so a changed value is a changed line (`JsonWriter` with an indent, `JsonWriter::Layout`).
- **Defaults are left out.** A field that has the value a default-constructed component has is not written, so a component with defaults is `{}`; a tag is `{}` too. A default that changes between versions is a deliberate migration. A float is written as its shortest text (`0.1`, not `0.10000000149`), a whole one as an integer, and reads back as the same bits; an enum is written by name (`TESERRA_ENUM`).
- **Stable ids.** `StableId {u64}` is a component, written as a hex string, given to an entity the first time it is saved (`writeScene()` adds it, which is why it takes a non-const `World`) and kept for good: saving the same world twice gives the same text. Ids are random (SplitMix64 from `std::random_device`; a test or a tool passes its own `SceneWriteOptions::newId`), so entities added on two branches do not collide. An id that two entities share is given to one of them. Entities are written in the order of their ids, so the order of a file does not depend on the world's.
- **References.** A field of type `Entity` (`CameraFollow::target`, `ParallaxLayer::camera`, `Parent`) is written as the id of the entity, or `null`, and read back as the new entity: all entities of a file are made first, so a reference may point to one that comes later. A reference to an entity that is not in the file (it has no saved component, or it is gone) is written as `null`, which is a default, so the field is left out.
- **Hierarchies.** `Parent` is saved like any component; on load its `finish` step removes it and calls `setParent()`, which builds the `Children` of the parent (`Children` is derived and not saved). A parent that is gone, or a cycle, leaves the entity without one.
- **The schema.** `SceneSchema` lists the component types a file can hold: `add<T>()` (a registered name, default-constructible, fields described or a tag, asserted) and `builtIn()` with `Transform`, `Parent`, `Disabled`, the camera components, `ParallaxLayer`, `Collider` and `PointLight2D`. Only what a game sets is in a component's field list: the state of `CameraFollow`, `CameraZoom` and `CameraTransition` is not saved. A component that needs more than a field table has a **codec** (#662): `SceneCodec<T>` with `write()` and `read()` for the members of its JSON object that no field describes, an asset by its virtual path, a variant, a list. This is a scoped exception to ADR-0034's rule that components do not write themselves: the table still handles every plain field, and the codec only the rest. With the renderer, `builtIn()` also has `Camera` (its projection, an orthographic or perspective object, its viewport, order and clear color), `SpriteRenderer` (its `texture` and `material` by path, its `uv`, size, pivot, tint, blend, layer and the rest), `TilemapRenderer` (its `tileset`), `Text` (its `font`, string, size, color and alignment) and `Tilemap` (its tile size and layers).
- **Unknown components are kept.** A component a file has and the schema does not (written by a newer engine, or by a plugin that is not loaded) is stored on its entity as `UnknownComponents` (its name and its value as compact JSON) and written back with the rest, sorted by name after the known ones: a round trip does not lose it. A field a component does not have any more is skipped, counted in `SceneLoad::skippedMembers` and logged.
- **Versions.** `kSceneFileVersion` is 1. A file of a newer version is refused (`Unsupported`); an older one goes through the migrations of the schema (`addMigration(from, fn)`, each turning the JSON of one version into the next); a missing migration is an error. Nothing of the world changes when a file is refused: everything that can make it unusable (JSON, `version`, `entities`, an id of 1 to 16 hex digits that no other entity has) is checked before an entity is made.
- **Assets.** An asset is written as its virtual path (`"texture": "game://hero"`), found through the registry that is given in `SceneWriteOptions::assets`, and loaded again by path through `SceneReadOptions::assets`. A texture a game makes in code under a path such as `game://atlas` is found only if the game registered it before the scene is read (the registry returns the asset it has under the path); a path nothing can load gives the registry's fallback and its log line, and the scene still loads. Without a registry an asset is left out when writing (with a warning) and skipped when reading (counted).
- **Tilemaps.** A layer is `{"name": "ground", "chunks": [{"at": [0, 0], "rows": [[...32 ids...], ...]}]}`: only chunks that have a tile, in the order of their coordinates, the bottom row first, 32 rows of 32 ids, one row per line, so a changed tile is a changed line. A chunk of another shape is skipped (counted) and the rest loads.
- **Sprites, particles and the interface** (#668). `SpriteAnimation` (a codec: its `clip` and `sheet` by path, its `frames`, `mode` by name, `fps`, `speed`, `playing`, `setSize`), `ParticleEmitter` (a codec: its texture by path, `blend` by name and every setting; the live particles, the waiting burst and the random state are not saved, so a loaded emitter starts again and `seed` keeps its look) and `UiRect`, `UiButton`, `UiSlider`, `UiProgressBar` (`direction` by name), `UiNineSlice` (field tables) round trip. What they do while running (`SpriteAnimation::time/frame/finished`, `UiButton::state`, the trail and hold of a progress bar) is not saved.
- **Not saved, on purpose:** derived components (`GlobalTransform`, `Children`, `UiResolved`), what a system keeps while it runs (`UiWidgetState`, `UiFocus`, `Tween` with its running tracks, `Timers`) and events (`UiClicked`, `UiValueChanged`, `AnimationFinished`); a test checks that none of them is in the schema. A game that wants its own tweens or timers in a scene saves the settings in a component of its own and starts them when the scene loads.
- **The golden files** (#664) `tests/golden/scene_v1.scene.json` and `scene_v1_render.scene.json` are the text `writeScene()` makes for scenes with every saved built-in component, compared as text, so a change of the format is a change of those files that a review sees; each also loads and saves as itself, which keeps old files readable. Run the scene tests with `TESERRA_UPDATE_GOLDENS=1` to write them, and bump `kSceneFileVersion` with a migration if files written before would no longer read.
- **Audio** (#668). `AudioSource` (a codec: its `clip` by path, its `bus` by name, `volume`, `pitch`, `loop`, `playing`, `spatial`, `minDistance`, `maxDistance`) and `AudioListener` (a tag) round trip in a build with the audio module; the voice that plays a source is not saved, so a loaded source starts playing again if `playing` is set. The codecs of the renderer and of audio share their member helpers in a private header. The list of saved components is in `component_names_test.cpp` and a test checks it against `SceneSchema::builtIn()` both ways.
- **Not yet:** prefabs are [below](#prefabs).

## Prefabs

`<teserra/scene/prefab.hpp>`, [ADR-0034](../adr/0034-scene-file-format.md), #663 (part of #582).

- **The asset.** A prefab is an entity tree in a `*.prefab.json` file: a scene file with a `"root"` member that names the entity everything else hangs from, with ids of its own. `Prefab` is the asset (the text of the file, checked to be an object with a root and a list of entities) and `PrefabLoader` reads it; `registerSceneAssetLoaders()` registers it (the App does, for its own registry). A prefab is loaded through the registry given in `SceneReadOptions::assets`, so its path is a virtual one (`assets://prefabs/goblin.prefab.json`).
- **Instances.** `spawnPrefab(world, schema, path, options, parent)` makes the entities of a prefab and returns their root, which has a `PrefabInstance {prefab, overrides, rootId}`; the others have a `PrefabPart {instance, source}` (the root of the instance and their id in the prefab). A parent attaches the root to it. A prefab that does not load, has no root or has a root that is not among its entities makes nothing, and neither does one with no asset registry. A member of a prefab that cannot be used is skipped and logged, as in a scene.
- **In a scene.** An entity of a scene file or a prefab file may be an instance: `{"id": "3", "prefab": "assets://prefabs/sword.prefab.json", "overrides": [{"path": "1/Collider/size", "value": [2, 2]}], "components": {"Parent": {"entity": "a"}}}`. The other prefab's entities are made under it (its root is this entity), its `components` are applied to the root (a `Transform` to place it, a `Parent`), and then the overrides. Prefabs in prefabs go up to `kMaxPrefabDepth` (16) deep, which also stops a prefab that has itself inside; the root of a prefab cannot itself be an instance (put it under a root of its own).
- **A scene saves the instance, not its entities.** `writeScene()` skips every entity with a `PrefabPart` and writes the root as `{"id", "prefab", "overrides", "components"}`, with only its `Transform` and `Parent` among the components (the rest come from the prefab). References to entities inside an instance are not saved (only the root has an id): reference the root. An instance whose prefab cannot be loaded keeps its `PrefabInstance`, so the next save writes it again and a missing file is not a lost entity.
- **Overrides.** An override is a path and a JSON value: `"<entity id>/<Component>/<field>"`, with the id the prefab gives the entity; for an entity that is itself an instance, `"<instance id>/<its entity id>/<Component>/<field>"`, as deep as the prefabs go. `setPrefabOverride()` applies one to a living instance and remembers it in its `PrefabInstance` (the same path again replaces the value); it is applied last when a scene or an instance is made. A path that does not name an entity of the prefab, a component that the entity has and that a scene saves, and a field of it, or a value that the field cannot take, is an error and changes nothing. An override can name an entity of the scene as a value (an `Entity` field is a scene id).
- **Hot reload** (#664). `PrefabLoader::reload()` replaces the text of a changed file in place (a file that is not a prefab leaves the old one), which bumps the asset's `version()`. `refreshPrefabInstances(world, schema, options)` makes the instances again whose prefab, or one inside it, has a newer version than the one they were made from (`PrefabInstance::version`): the entities under the root are destroyed and made again, the overrides are applied to them, and the root stays the same entity with its `Transform`, `Parent`, `Disabled` and the components the game added. What a game attached under the root is lost. A prefab that does not load leaves its instances as they are. A game calls it after the registry reloaded changed files; the App does not yet, and a scene file is not an asset yet, so a scene is not reloaded (#671).
- **Scene files reload too** (#671). A scene file is an asset (`SceneFile`, the text of a `*.scene.json`, with a loader that reloads in place and keeps the old text if the new one is not a scene file). `reloadScene(world, schema, json, previous, options)` reads a changed file into the entities that the last `readScene()` or `reloadScene()` made (`previous`), found by their `StableId`: an entity in both keeps its identity (handles stay valid), its components of the schema, its prefab instance and its parent are taken off and read from the file again, what a game added that the schema does not know stays, an entity the file dropped is destroyed with its instance parts (its children are set free, not left pointing at it), and a new one is made. Runtime changes to the entities of the file are lost, as with any reload; nothing is touched if the file cannot be read.
- **In the App.** `App::sceneSchema()` is the schema the App reads files with (`SceneSchema::builtIn()`; a game adds its own components). With hot reload on, after the registry reloads changed files the App refreshes the prefab instances of every scene (`refreshPrefabInstances()`), and reads again the scene files that were given to `App::watchSceneFile(scene, path, load)`, so editing a prefab or a level while the game runs shows without the game calling anything. `destroyPrefabParts()` destroys the entities under an instance root.

## Determinism

A game that replays from a seed and recorded input needs every random choice to come from a seed. `teserra::Random` (`<teserra/core/random.hpp>`, #626, part of #605) is the engine's generator: xoshiro256++ seeded through SplitMix64, written with integer operations, so the same seed gives the same numbers on MSVC, GCC and Clang. `std::uniform_*` and `std::mt19937`'s distributions are not used because they differ between standard libraries.

- **Distributions are written out:** `nextFloat()` (steps of 2^-24, exact in `f32`), `range(min, max)` (integers, both ends included, no modulo bias by Lemire's multiply and reject; floats half-open), `chance()`, `insideUnitCircle()`, `onUnitCircle()`, `shuffle()`, `pick()` and `weighted()`.
- **Streams:** `stream(id)` gives a generator derived from the seed and an id, not from the draws so far, so adding a random call in one system does not change what another rolls.
- **State:** `state()` and `setState()` (a `RandomState`, 40 bytes) save and restore the sequence for saves and replays.
- **Bit-exact:** the integer outputs and `nextFloat()` always. `insideUnitCircle()` and `onUnitCircle()` use only `+`, `*` and a correctly rounded `sqrt` and division, so they are too unless the compiler fuses multiply-add or reorders floating point (`-ffast-math`), which the engine does not use.
- **Known-answer tests** pin the first numbers of two seeds against a reference implementation in another language, so a change of the sequence is a visible break.

- **The App's seed** (#631): `AppConfig::seed` or `--seed N` sets the seed of the run; without one it comes from the clock and the App logs `Seed 123 (--seed 123 repeats the run)`, so a bug report or a crash bundle can say how to repeat it. `App::seed()` returns it, for a game's own streams (`Random{app.seed()}.stream(id)`).
- **A `Random` resource in every scene:** the transform, time and other resources of a scene's world include a `teserra::Random`, which the App seeds with the run's seed when the scene first runs (seed 1 in a scene without an App, so tests are deterministic). A system takes it with `.writesResource<Random>()`: one system writes it at a time, so give parallel systems their own `stream()`.

- **Replays** (`<teserra/platform/replay.hpp>`, #605). A `Replay` is the input of a run, frame by frame: a header (the seed, the game's name and the engine version that recorded it) and, for each frame, its length (`delta`, what the fixed-step accumulator and `Time` were fed) and the input events that came (keys, mouse buttons, movement and scrolling, text, focus, and gamepad connections, buttons and axes; the events of the window itself, a resize or a close request, are the machine's and are left out). `ReplayRecorder::recordFrame(delta, events)` collects them, `serializeReplay()` writes the bytes (`TRPL`, a version, then fixed-size little-endian fields, the same on every platform) and `parseReplay()` reads them back, refusing what is not a replay, any truncated file, another version, an unknown event or a frame count that cannot fit, without crashing. `ReplayPlayer` hands the frames over in order. Playing a replay back needs the same seed, the same frame lengths and a simulation that depends on nothing else, which is what the rest of this section is for. - **In the App** (#605): `--record FILE` (or `AppConfig::recordReplay`) makes the App write a replay when `run()` ends: the run's seed, the length of every frame (the time the frame timer was ticked with, so the fixed steps and `Time` repeat) and the input events of the frame as the game saw them. `--replay FILE` (`AppConfig::playReplay`) plays one back: its seed replaces the configured one, each frame is ticked at the recorded time and gets the recorded events instead of the real keyboard, mouse and gamepad (the window's own events, a close request, still reach the game), and the run ends after the last recorded frame. A file that is not a replay stops the start with an error, and a replay of another engine version plays with a warning that it may not repeat. Every game gets both flags, Lantern Rush included.

Playtest bots and a thread-count independent job schedule are the next slices of #605.

## Roadmap: from simple and correct to benchmarked and optimized

| Stage | Content | Exit criterion |
|---|---|---|
| 1. Correct (v0.1, iteration "Custom ECS core") | Registry, sparse-set pools, views, exclusion, tests incl. randomized comparison against a naive reference model | All invariants covered by tests; ASan clean |
| 2. Usable (v0.1, iteration "Scene, transforms and systems") | Commands, resources, events, schedule with declared access, scenes | Demo game written without touching ECS internals |
| 3. Measured (v0.1) | Catch2 benchmarks: create/destroy 100k, iterate 1 and 3 components over 100k, add/remove tags 10k/frame, view with 50% overlap | Baseline numbers recorded in the benchmark PR and in ecs docs |
| 4. Optimized (v0.2+) | Per-entity component mask, sorted pools, owning groups for hot combinations, view caching | Each change shows a benchmark improvement ≥10% on the target case without regressing others |
| 5. Parallel (v1.0+) | Parallel executor over declared access, job system | Same results as sequential execution in determinism tests |
| 6. Data-driven (v0.3+) | Serialization, prefabs, editor inspection, scripting bindings from metadata | Round-trip save/load tests |

**Stage 3 baseline** (#114, `benchmarks/ecs/ecs_bench.cpp`, Release on the reference machine in `benchmarks/README.md`, mean of 50 samples):

| Benchmark | Mean | Per entity |
|---|---|---|
| create 100k | 1.42 ms | 14 ns |
| destroy 100k (half with three components) | 1.92 ms | 19 ns |
| iterate 1 component over 100k | 538 µs | 5.4 ns |
| iterate 3 components over 100k | 1.10 ms | 11 ns |
| add + remove a tag on 10k of 100k | 162 µs | 8 ns per operation |
| view with 50% overlap over 100k | 412 µs | 8.2 ns per match |

Stage 4 starts from these. A one-component view walks a dense array, yet costs 5.4 ns per entity, which points at per-element overhead in the view iterator. Destroy visits every pool, and a per-entity mask did not make it faster (#145).

Reference reading (not dependencies): Michele Caini's "ECS back and forth" series (EnTT), Sander Mertens' "Building an ECS" series (flecs), Bevy ECS documentation.
