# ADR-0033: 2D physics on Box2D v3, behind engine-owned components

- **Status:** Proposed
- **Date:** 2026-12-12
- **Related:** #128 (2D physics epic), #597 (the 1.0 epic), #605 (determinism), [ADR-0007 custom ECS](0007-custom-ecs.md), [ADR-0029 job system](0029-job-system.md), [ecs.md](../architecture/ecs.md#collision)

## Context

The engine has axis-aligned colliders with layers and a grid broadphase, tile collision sweeps, and steering for crowds. It has no rigid bodies, no shapes other than boxes, no joints, no raycasts or shape casts, no continuous collision and no way to push a body with a force. Platformers, top-down physics games, ragdoll-like toys and anything with stacking or rolling need these, and a 1.0 2D engine is expected to have them.

Constraints from the rest of the engine:

- Physics runs in the fixed step ([`FixedStepAccumulator`](../architecture/platform-abstraction.md#interfaces)); transforms are 3D but 2D games use x, y and the rotation around z.
- Replays and playtests (#605) need the same inputs to give the same bodies, so the solver must be deterministic on one build, and ideally across the compilers the engine supports.
- The job system ([ADR-0029](0029-job-system.md)) should do the parallel work, not a second thread pool.
- Games own components as plain data; the physics world is a resource of a scene.

## Decision (proposed)

- **Use Box2D v3** (MIT license, a C library, data-oriented, with SIMD solving, continuous collision, joints, sensors, shape casts and a hook for a user task system) as the solver, behind the engine's own types. A game never includes Box2D.
- **Engine-owned components in `scene`** (a new `physics2d` module above `scene` if it grows): `RigidBody2D` (type: static, kinematic, dynamic; linear and angular damping; gravity scale; fixed rotation; bullet), `Collider2D` (shape: circle, box, capsule, polygon, edge chain; density, friction, restitution; layer and mask as the existing `Collider`; sensor), joints (distance, revolute, prismatic, weld, mouse) as components, and `CharacterController2D` for the common platformer case.
- **The world is a resource** (`PhysicsWorld2D`) of the scene. A system in the fixed step creates and destroys Box2D bodies from the components, steps the world, and writes the transforms back; between fixed steps the transform is interpolated for drawing. Contact begin and end go out as the same `CollisionStarted` and `CollisionEnded` events as today, so existing code keeps working.
- **Queries**: `raycast`, `shapeCast` and `overlap` on the resource, with layers, in world units.
- **Units**: world units are meters; the default gravity is 9.81; the step is the engine's fixed step.
- **Jobs**: Box2D's task hooks run on the `JobSystem`.
- **Debug draw**: shapes, joints, contacts and sleeping bodies through the existing debug draw and the debug UI.
- **The first piece of work is a spike** (the Decisions needed in #128): the vcpkg port and its version, a replay test that steps a scene of a few hundred bodies on MSVC, GCC and Clang and compares the state hash frame by frame, and the cost per step against the 5 000 body case of the performance baseline. If the spike fails the determinism check, the fallback is the second option below.

## The spike (#968, 2026-12-24)

Box2D 3.1.1, the version of vcpkg's port, stepped 1,800 times with 600 mixed bodies, a rope of joints and bullets, the state hashed after every step:

- **Determinism**: the same hashes with MSVC 19.44 and 19.52, Clang 21 and GCC 13, 15 and 16, and with 1, 2, 4 and 8 threads of the `JobSystem`. GCC 14 and later on Ubuntu 26.04 first differed, because they fuse multiply-add in the code around Box2D (Box2D's own build turns it off); `-ffp-contract=off` for the engine (#983) fixes that. The fallback is not needed.
- **Cost** of 5,000 awake bodies, median per step: 4.2 ms on 1 thread, 1.4 ms on 4 and 1.0 ms on 8 on the reference machine; 4.3 to 5.6 ms, 2.1 to 3.2 ms and 2.4 to 3.6 ms on CI runners.
- **Where it lives**: a module `physics` in layer 4 that depends only on `core` ([physics.md](../architecture/physics.md)), with the components and the system in `scene`, instead of a module above `scene`. It is tested without a scene, and the portable build has it.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **An own solver** (sequential impulses, boxes, circles and polygons, built on the existing grid broadphase) | Full control and determinism by construction, and no dependency, but a rigid body solver with stable stacking, continuous collision and joints is months of work and a long tail of bugs. It is the fallback if Box2D cannot give the determinism the replays need. |
| **Chipmunk2D** (C, MIT) | Mature and small, but less active, with no built-in task system hook and no continuous collision comparable to Box2D v3's. |
| **Box2D v2.4** | A long-used API, but single-threaded, and v3 is the maintained line. |
| **Rapier** (Rust) | A good engine, but a second toolchain and an FFI boundary for a C++ project. |
| **No physics, only better collision** | Keeps the engine small, but platformers and physics toys are the first things a 2D engine is asked for. |

## Consequences

**Positive**
- Stable stacking, continuous collision, joints, sensors and queries from a solver many games have shipped with.
- The existing collision events and layers carry over, so the showcase game and examples do not change.
- The engine's own types hide the library, so it could be replaced.

**Negative / costs**
- A third-party dependency (the ADR process requires one for it), with a vcpkg port to keep working on Windows and Linux.
- Box2D's units, tuning and sleeping behavior shape how games feel; the defaults have to be documented.
- Two collision systems exist during the move: the grid broadphase for crowds and tile sweeps stays for the cases it serves (thousands of steered agents), and physics bodies use Box2D's.

**Follow-up work**
- The spike, then the break-down of #128 into 1-6 h issues, the debug UI window, the editor's collider gizmos (#129), and serialization of the components ([ADR-0034](0034-scene-file-format.md)).

## Revisit if

- The spike cannot make the same replay give the same state on MSVC, GCC and Clang (then the own solver, or Box2D only for non-replayed games).
- Box2D v3's API or license changes, or the port stops being maintained.
- A game needs soft bodies or fluids (a different library, next to this one).
