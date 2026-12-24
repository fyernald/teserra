# Physics

The physics module (`teserra_physics`, layer 4) simulates rigid bodies in 2D: bodies made of shapes fall, collide, stack, slide and bounce. The solver is Box2D v3, private to the module ([ADR-0033](../adr/0033-2d-physics-library.md)): no public header shows it, and `check_gl_leaks.py` and the header check refuse it anywhere else.

Related: [ECS: collision](ecs.md#collision), [determinism](ecs.md#determinism), [threading](threading.md).

## Scope

| Now | Next (#128) |
|---|---|
| `World2D`: bodies, shapes, materials, layers, forces, sleep (#972) | Steps on the job system (#973) |
| Used directly, from a system of the game | Components and a fixed step system in `scene` (#974), interpolated drawing (#975) |
| | Contact events and sensors (#976), raycasts and overlaps (#977), joints (#978), tilemaps as ground (#979) |

The module depends only on `core`. It knows nothing of entities, scenes or tilemaps: a caller gives each body a number of its own (`BodyDef::user`) and gets it back with every move. `scene` will use it like any other caller.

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
- **Sleep**: bodies at rest are not simulated until something touches them, and are in no list of moves, so a level full of resting crates costs next to nothing. `setGravity()` does not wake them.
- **Handles** are opaque 64-bit values. That of a destroyed body stays invalid (`contains()`).
- **One thread at a time** uses a world, and worlds are created and destroyed on one thread. A step allocates nothing on the engine's side once the list of moves has grown to the number of moving bodies; Box2D keeps its own memory between steps.

## Determinism

The same calls in the same order give the same bodies, bit for bit, on MSVC, Clang and GCC and on any number of threads, so replays (#605) can include physics. The spike of #968 compared the state of 1,800 steps on six compilers; a test in `world2d_test.cpp` pins the hash of a scene, which CI checks on each platform.

- Box2D and the engine are compiled without fused multiply-add (`-ffp-contract=off`, #983).
- `Rotation::fromAngle()` and `angle()` do not use the trigonometry of the standard library, which differs between platforms. A game that computes a velocity with `std::sin` has the same concern.
- A new version of Box2D may change the results: replays belong to the engine version that recorded them.

## Cost

Measured by the spike of #968 with 5,000 awake bodies, median per step: 4.2 ms on one thread of the reference machine, 1.4 ms on 4 and 1.0 ms on 8; 4.3 to 5.6 ms on one thread of the CI runners. `World2D` uses one thread until #973.
