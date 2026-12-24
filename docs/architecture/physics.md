# Physics

The physics module (`teserra_physics`, layer 4) simulates rigid bodies in 2D: bodies made of shapes fall, collide, stack, slide and bounce. The solver is Box2D v3, private to the module ([ADR-0033](../adr/0033-2d-physics-library.md)): no public header shows it, and `check_gl_leaks.py` and the header check refuse it anywhere else.

Related: [ECS: collision](ecs.md#collision), [determinism](ecs.md#determinism), [threading](threading.md).

## Scope

| Now | Next (#128) |
|---|---|
| `World2D`: bodies, shapes, materials, layers, forces, sleep (#972) | |
| Steps on the job system (#973) | |
| Components and a fixed step system in `scene` (#974), drawn smoothly between the steps (#975) | |
| Contact events, sensors and hits (#976) | |
| Raycasts, shape casts and overlaps (#977) | |
| Joints (#978) | |
| Tilemaps as ground (#979) | |
| Characters (#980) | |
| Debug drawing and a debug window (#981) | |

The module depends only on `core`. It knows nothing of entities, scenes or tilemaps: a caller gives each body a number of its own (`BodyDef::user`) and gets it back with every move. `scene` uses it like any other caller.

## A world

```cpp
TESERRA_TRY_ASSIGN(physics::World2D world, physics::World2D::create());

const physics::BodyHandle ground = world.createBody({.settings = {.type = physics::BodyType::Static}});
TESERRA_TRY(world.addShape(ground, physics::Box{.size = {40.0F, 1.0F}}));

const physics::BodyHandle crate = world.createBody({.position = {0.0F, 10.0F}, .user = 7});
TESERRA_TRY(world.addShape(crate, physics::Box{}, {.density = 2.0F, .friction = 0.4F}));

world.step(1.0F / 60.0F); // the fixed step
for (const physics::BodyMove& move : world.moves()) {
    // move.user, move.position, move.rotation
}
```

- **Units** are meters, kilograms, seconds and radians, +Y is up and the default gravity is 9.81 downward. The solver is tuned for bodies between 0.1 and 10 meters: a game whose world unit is a pixel has to scale.
- **Bodies** are `Static` (ground), `Kinematic` (moved by their velocity, pushed by nothing: lifts, doors) or `Dynamic`. `BodySettings` holds what can change while a body lives. A dynamic body gets its mass from the density of its shapes; without a shape no force moves it.
- **Shapes** are `Circle`, `Box`, `Capsule`, `Polygon` (convex, up to 8 corners) and `Chain`, in the body's space; a body can have many. `addShape()` returns an error for a shape that cannot work (no area, a number that is not finite, a chain on a dynamic body), since shapes come from data files and tools too. Wrong handles and numbers that are not finite elsewhere are bugs and asserted.
- **Chains** are ground. Boxes side by side catch a sliding body at their seams; the lines of a chain know their neighbours and do not. A chain stops only what comes from the right of its direction: ground goes from right to left.
- **Fast bodies** do not pass through static ones. `bullet` extends that to moving bodies, at a cost.
- **Sleep**: bodies at rest are not simulated until something touches them, and are in no list of moves, so a level full of resting crates costs next to nothing. `setGravity()` does not wake them; new settings (`setSettings()`), shapes and joints wake their body, and `setTransform()` wakes the body, what it leaves and what it gets to.
- **Contacts** (#976): `begun()` and `ended()` list the pairs of shapes that began or stopped touching in the last step, by the numbers of the shapes (`ShapeDef::user`), also when a shape was removed. A shape with `sensor` stops nothing and only reports what overlaps it; one with `reportHits` puts its hits at over 1 m/s in `hits()`, with the point, the normal and the speed.
- **Queries** (#977): `raycast()` and `raycastAll()`, `shapeCast()` and `overlap()` ask what is where between two steps, by layer mask, without sensors unless asked and without one body that asks. Hits come sorted by distance, overlaps by the numbers of the shapes; nothing is allocated when the caller's vector has room.
- **Joints** (#978) hold two bodies, or one and the world: `Distance` (a rod, a rope, a spring), `Revolute` (a hinge), `Prismatic` (a slider), `Weld`, `Wheel` and `Mouse` (dragging), with limits, a motor, a spring and a breaking force. `setJoint()` changes the numbers of a live one without a jerk. A joint goes with its bodies; `broken()` lists those that the last step broke.
- **Chains** are ground made of lines, one-sided, for bodies that are not dynamic. `before` and `after` say where the ground goes on in another chain, so nothing bumps where the two meet. With `oneWay` (#979) a body can also jump up through the line and land on it from above; a line holds what comes from above within a step, and what it already held.
- **Handles** are opaque 64-bit values. That of a destroyed body stays invalid (`contains()`).
- **One thread at a time** uses a world, except for queries, which many threads may run while none changes it. Worlds are created and destroyed on one thread. A step itself can use many ([below](#threads)). It allocates nothing on the engine's side once the list of moves has grown to the number of moving bodies; Box2D keeps its own memory between steps.

## A first level

What a game does, step by step, with the [example](../../examples/physics_playground/main.cpp) to try it (#982):

1. **Ground.** An entity with a `Transform` and a `Collider2D`; hills are a `Chain`, from right to left. For a map of tiles add a [`TilemapCollider2D`](#tilemaps) instead.
2. **Things that fall.** A `Transform`, a `RigidBody2D` and a `Collider2D`, and a sprite of the same size. The `Transform` moves by itself.
3. **The player.** A [`CharacterController2D`](#characters) for someone who walks and jumps; a plain body for a ball or a ship.
4. **Doors, ropes, cars.** A [`Joint2D`](#joints) on the part that hangs on the other. `Wheel` with a `spring` and a `motor` makes a car, capsules joined by `Revolute` a rope.
5. **Things that happen.** A `sensor` for a goal or a trap and [`CollisionStarted`](#events) in a system; `reportHits` for the sound of a blow.
6. **Asking.** [`raycast()` and `overlap()`](#queries) for a line of sight, an explosion or what is under the mouse.
7. **Something is odd?** [Look at what the solver sees](#seeing-it). Usual reasons: sizes in pixels rather than meters, a `Transform` set every frame (which moves a body through walls; set `linearVelocity`), a chain that runs from left to right.

## In a scene

`<teserra/scene/physics.hpp>` (#974). Games give entities plain components, and a system does the rest:

```cpp
const Entity ground = scene.spawn();
scene.add<Transform>(ground);
scene.add<Collider2D>(ground, Collider2D{.size = {40.0F, 1.0F}}); // no RigidBody2D: ground

const Entity crate = scene.spawn();
scene.add<Transform>(crate, Transform{.position = {0.0F, 10.0F, 0.0F}});
scene.add<RigidBody2D>(crate);
scene.add<Collider2D>(crate);
```

- **`RigidBody2D`** makes an entity with a `Transform` a body: its type, dampings, gravity scale, fixed rotation, bullet and sleep, and its velocities, which each step writes and a game may set. The step writes the x, y and rotation of the `Transform`; z stays.
- **`Collider2D`** is a shape: `Box`, `Circle`, `Capsule` (all by `size`), `Polygon` or `Chain` (by `points`), with an offset, an angle, a material, a layer and a mask. It belongs to the `RigidBody2D` of its entity or of the nearest ancestor that has one, so a body of many shapes is an entity with children. With none above it, it is static ground. `Collider`, the box that only reports overlaps ([ecs.md](ecs.md#collision)), is independent of it.
- **The system** (`teserra.physics`) runs first in `FixedUpdate`: it compares the components with what it last saw or wrote, makes, changes and removes bodies and shapes, steps by `Time::fixedStepSeconds()` and writes back what moved. A game's system that sets velocities for the same step is added `.before(kPhysicsSystemName)`; others act on the next step.
- **Setting a `Transform`** puts the body there at once, through whatever is between. To move something with collisions, set `linearVelocity`; for lifts and doors on a `Kinematic` body.
- **Scale** applies to the shapes, that of parents too, and a mirrored sprite keeps its shape. A circle under a scale that is not uniform takes the larger one, and a turned box becomes a parallelogram.
- **A body under a parent** is simulated in the world, and its `Transform` stays relative to the parent. When the parent is moved, the body goes with it at once, like any set `Transform`: bodies that should only collide with a moving one are better off without a parent.
- **Disabled and destroyed** entities have no body, nor have the shapes under them. An enabled one starts again with the velocity it had.
- **`PhysicsWorld2D`**, a resource, has the gravity, the body of an entity and the solver's world, for forces. The world is made when a step finds the first component: a scene without physics has none and only looks at two empty pools. `Scene::reset()` removes the bodies and keeps the gravity.
- **Bad shapes** (no area, a chain on a dynamic body) are logged once and left out until the component changes.
- **Saved** in [scene files](ecs.md#scene-files), velocities included; `StateHasher::builtIn()` covers them for replays. Contacts and sleep are not saved: a loaded scene starts awake.

### Events

Contacts go out as the events that `Collider` sends too, so code that listens to them works for bodies (#976):

- **`CollisionStarted`** and **`CollisionEnded`**, once a pair of entities that have a `Collider2D`, however many shapes touch. For a body made of children they name the child that was hit; its body is the nearest `RigidBody2D` above. An entity that is destroyed, disabled or loses its collider while it touches ends its pairs in the next step, so its id in `CollisionEnded` may be dead. A collider that changes while it touches sends nothing.
- **`Collider2D::sensor`** makes a collider that sends the two and stops nothing. It has no continuous collision: give trigger areas the width that the fastest thing covers in a step.
- **`CollisionHit`**, for the colliders with `reportHits`: the point, normal and speed of a hit at over 1 m/s, once a pair and step, for sounds and damage.
- **Order.** Each step sends its events in the order of the pairs, on any number of workers. A system in `Update` sees those of every step of the frame.

### Joints

A `Joint2D` joins the body of its entity to that of `other` (#978). Like a `Collider2D` it can be on a child, so a body with several joints has them on children.

```cpp
// A door on its frame, open by up to a quarter turn, that a blow of 400 newtons tears off.
scene.add<Joint2D>(door, Joint2D{.type = physics::JointType::Revolute,
                                 .other = frame,
                                 .anchor = {-0.5F, 0.0F},
                                 .otherAnchor = {0.5F, 0.0F},
                                 .limited = true,
                                 .upper = 1.57F,
                                 .breakForce = 400.0F});
```

| Type | Holds | Lets move | `lower`, `upper` | Motor |
|---|---|---|---|---|
| `Distance` | two points `length` apart | turning; with limits or a spring, the length | lengths | along the line |
| `Revolute` | two points together | turning | angles | turns |
| `Prismatic` | the angle and the axis | along `axis` | way along the axis | along the axis |
| `Weld` | point and angle | nothing; with a spring it gives way | | |
| `Wheel` | the axis | along `axis` with its spring, and turning | way along the axis | turns |
| `Mouse` | nothing | a point is pulled to `otherAnchor` in the world, by up to `motorForce` | | |

- **A rope** is a `Distance` joint with `limited` and an `upper` length; a **spring** is one with `spring`, how often it swings in a second.
- **Both ends are explicit**, `anchor` and `otherAnchor`, and not taken from where the bodies are when the joint is made: a scene saved in the middle of a swing goes on the same way. Bodies that start apart from what the joint asks for are pulled together.
- **What it hangs on** is an entity with a body: a `Collider2D` alone will do, or a `Static` `RigidBody2D` without a shape. While one of the two has none (disabled, destroyed) the joint holds nothing.
- **Changing it** works like any component: a game sets `motorSpeed` or the point of a `Mouse` joint, and the next step has it.
- **Breaking.** A step in which the force or torque is over `breakForce` or `breakTorque` sets `broken` and sends `JointBroken`. The component stays, and is saved as broken; setting `broken` to false mends it.
- **Joined bodies** do not collide with each other unless `collide` says so.
- Joints give way a little under load: a long chain of light bodies with a heavy one at its end stretches.

### Tilemaps

A `TilemapCollider2D` next to a `Tilemap` makes ground of the solid tiles of one of its layers (#979):

```cpp
scene.add<Tilemap>(level, map);
scene.add<TilemapRenderer>(level, TilemapRenderer{.tileset = tiles}); // the collisions are the tileset's
scene.add<TilemapCollider2D>(level, TilemapCollider2D{.tileLayer = "ground"});
```

- **Which tiles** are solid, with which [shape](../adr/0036-tile-terrains-and-shapes.md) and which are one-way, comes from the tileset of the entity's `TilemapRenderer`, or from `tiles` for a map without one (a server, a test).
- **Outlines, not boxes.** `tileOutlines()` (`<teserra/scene/tile_outlines.hpp>`) goes round whole areas of tiles, and a line that leaves a chunk knows where it goes on in the next one. So a ball rolls over a floor of tiles as over one long box. One-way tiles are the lines of their tops.
- **Changes.** Every `setTile()` that changes a tile gives its chunk a new `revision`. The next step makes the ground of the changed chunks again, and of their neighbors when the change is within 2 tiles of the edge; a layer without a change costs one comparison. Bodies that slept on a changed chunk wake up.
- **Hollow.** The lines stop what comes from outside. A body that a new tile covers is inside the ground and is not pushed out: `pushOutOfTiles()` finds the way out.
- **Bodies.** The ground belongs to a body like a `Collider2D`, so tiles on a `Kinematic` body are a moving platform. A `Dynamic` one cannot be made of tiles.
- Only orthogonal tilemaps; another one logs a warning and has no ground.

### Characters

The hero of a platformer is no crate: it stops when the player lets go, climbs stairs and never tips over. A `CharacterController2D` (`<teserra/scene/character_controller.hpp>`, #980) moves a `Kinematic` body with a `Capsule` or a `Circle` that way:

```cpp
scene.add<RigidBody2D>(hero, RigidBody2D{.type = physics::BodyType::Kinematic});
scene.add<Collider2D>(hero, Collider2D{.shape = ColliderShape::Capsule, .size = {0.6F, 1.6F}});
scene.add<CharacterController2D>(hero);

// Each frame:
character.velocity.x = axis * 6.0F;
if (jump && character.grounded) {
    character.velocity.y = 9.0F;
}
```

- **Its velocity is its own.** The game sets `velocity`; each step adds the gravity in the air, moves the body and takes away what a wall, a ceiling or the ground stopped. The body gets the velocity that brings it there, so crates and sensors meet it like any kinematic one.
- **On the ground** it goes to the side at `velocity.x`, up and down slopes of up to `maxSlope`, as `moveAgainstTiles()` does, and over steps of up to `stepHeight`, in both directions without leaving the ground. It stands still on a slope, and slides down steeper ones as fast as it would fall.
- **Platforms** take it along whichever way they move, and `ground` and `groundVelocity` say which one. Leaving one adds its velocity. One-way ground lets it up through, and down with `dropThrough`.
- **Bodies in its way** are pushed with up to `pushForce`; heavier ones are walls. What it stands on does not feel its weight.
- **It sees** what the layers of its collider collide with, other characters included.
- **How it works**: `physics::moveCharacter()` (`<teserra/physics/character.hpp>`) sweeps the capsule through the world as the last step left it, half a centimeter off every surface, so it neither tunnels nor catches on seams. It allocates nothing.

### Queries

`PhysicsWorld2D` asks the solver what is where, and gives entities (#977): `raycast()` for the first one on a line (line of sight, a bullet that hits at once, the ground under a foot), `raycastAll()` for all of them, `shapeCast()` for a shape that moves and `overlap()` for an area or, with a circle of radius 0, what is under the mouse.

```cpp
const PhysicsWorld2D& bodies = ctx.resource<const PhysicsWorld2D>();
if (const auto ground = bodies.raycast(feet, {0.0F, -0.1F}, {.mask = kGround, .ignore = hero})) {
    // ground->entity, ground->point, ground->normal, ground->distance
}
```

They see the bodies as the last fixed step left them: a `Transform` that was set since counts from the next step, and an entity that was destroyed since can still be found. A ray does not count what it starts in; a cast shape does, at a distance of 0. A system that declares `readsResource<PhysicsWorld2D>()` may run in parallel with others that ask.

### Seeing it

When a body does something odd, look at what the solver has (#981). The **Physics** window of the debug UI (`debugui::PhysicsWindow`) shows for each scene how many bodies (and how many of them are awake), shapes, contacts and joints it has, how long the last step took, with a graph for the active scene, and has the switches of `PhysicsDebug`. A game can set that resource itself:

```cpp
#include <teserra/scene/physics_debug.hpp>

scene.world().resource<PhysicsDebug>().enabled = true;
```

- **What is drawn**, over the picture and in the scene's `DebugDrawList`: the shapes (static bodies green, kinematic ones blue, dynamic ones pink and gray while they sleep, sensors in the color of wheat, bullets turquoise), the points of contact with their normals (green in their first step, then blue), the joints with their limits and, off by default, the centers of mass with the axes of the body.
- **It shows the last fixed step**, so a body that is drawn between two steps can be a little behind its outline.
- **Off, it costs nothing**: the system `teserra.physics_debug` returns at once. On, every shape of the world is drawn, also outside the view.
- Without a scene, `World2D::debugLines()` gives the same lines, and `stats()` the numbers.

### Between the steps

A frame falls between two fixed steps, so a body drawn at its `Transform` would stand still in some frames and jump in others. `StepMotion2D` (`<teserra/scene/step_motion.hpp>`, #975) has where a step took an entity from and to. The transform system puts the `GlobalTransform` between the two, by `Time::fixedStepFraction()`: the share of a step the App's accumulator carries over.

- **The `Transform` stays the simulated one**, so replays and state hashes do not depend on it, and game code reads what the solver has. The `GlobalTransform`, up to one step behind, is what is drawn, and what children, cameras and sounds go by. `CameraFollow` follows a body where it is drawn.
- **No smear.** The two poses count only while the `Transform` is where the step put it, so an entity that a game moves is drawn there at once. Its z and scale are always its own.
- **Off per body** with `RigidBody2D::interpolate = false`.
- **A game's own fixed step system** can write a `StepMotion2D` for what it moves, and gets the same drawing.
- A scene that no App runs has a fraction of 1: everything is drawn at its `Transform`.

## Threads

`WorldDef::jobs` gives a world the `JobSystem` of the App, which has to outlive it; a scene passes the one its schedule runs with, and makes its world again when that changes. Box2D splits a step into tasks; they run as jobs, and the thread that steps helps while it waits, so there is no second thread pool. A step with fewer than 256 awake bodies stays on the calling thread, which is faster than waking the others.

- The result does not depend on the number of workers, including none.
- Box2D keeps memory for each thread, made with the world. If the job system gets more workers later (the Jobs window can do that), steps stay on the calling thread; with fewer they are shared among those.

## Determinism

The same calls in the same order give the same bodies, bit for bit, on MSVC, Clang and GCC and on any number of threads, so replays (#605) can include physics. The spike of #968 compared the state of 1,800 steps on six compilers; a test in `world2d_test.cpp` pins the hash of a scene, which CI checks on each platform.

- Box2D and the engine are compiled without fused multiply-add (`-ffp-contract=off`, #983).
- `Rotation::fromAngle()` and `angle()` do not use the trigonometry of the standard library, which differs between platforms. A game that computes a velocity with `std::sin` has the same concern.
- A new version of Box2D may change the results: replays belong to the engine version that recorded them.

## Cost

`teserra_physics_bench "[physics]"`, one step of boxes piled up in a pit that never sleep, on the reference machine (8 cores, Release):

| Bodies | Calling thread only | 1 worker | 3 workers | 7 workers | 15 workers |
|---|---|---|---|---|---|
| 250 | 0.09 ms | 0.10 ms | 0.10 ms | 0.10 ms | 0.12 ms |
| 500 | 0.22 ms | 0.15 ms | 0.10 ms | 0.18 ms | 0.14 ms |
| 1,000 | 0.62 ms | 0.40 ms | 0.30 ms | 0.22 ms | 0.25 ms |
| 5,000 | 3.77 ms | 2.24 ms | 1.36 ms | 0.88 ms | 0.87 ms |

In a scene, the components come on top: 5,000 bodies with a `Transform`, a `RigidBody2D` and a `Collider2D` take 1.96 ms a step with 7 workers (4.55 ms on one thread), an eighth of a frame at 60 FPS ([benchmarks](../../benchmarks/README.md#rigid-bodies-physicsworld2d_benchcpp-scenephysics_benchcpp)).

The spike of #968 measured 4.3 to 5.6 ms for 5,000 bodies on one thread of the CI runners.
