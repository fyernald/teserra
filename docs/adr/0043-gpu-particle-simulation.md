# ADR-0043: GPU particles on RHI compute pipelines, the CPU path as the default and fallback

- **Status:** Proposed
- **Date:** 2026-12-18
- **Related:** [#595](https://github.com/fyernald/teserra/issues/595), [ADR-0004](0004-opengl-45-dsa-first-backend.md), [ADR-0005](0005-explicit-rhi-design.md), [ADR-0017](0017-shader-pipeline.md), [RHI scope](../architecture/rhi.md#scope), [renderer: particles](../architecture/renderer.md#particles), [v1 performance budget](../architecture/memory-and-performance.md#v1-performance-budget), [benchmarks](../../benchmarks/README.md)

## Context

Particles are simulated on the CPU by `teserra.particles` and drawn as sprites: extraction writes one `SpriteDrawItem` per live particle, and the sprite batcher expands each to four 28-byte vertices in the frame's upload ring. 10,000 particles cost 19.9 µs to simulate and 98.0 µs to extract on Desktop A (Release). Both grow linearly, so the CPU path costs about 12 ns per particle before batching and upload:

| Live particles | Simulate + extract (CPU) | Vertex upload per frame |
|---|---|---|
| 10,000 | 0.12 ms | 1.1 MB |
| 100,000 | about 1.2 ms | 11 MB |
| 1,000,000 | about 12 ms | 112 MB |

One million particles would take most of a 60 FPS frame on one core and push more than 100 MB a frame through the upload ring. Jobs and SIMD could divide the simulation, but not the extraction, sorting and upload, which are the larger part. #595 asks for "a demo of 1 000 000 particles inside the budget on the reference desktops, or a documented reason the CPU path is the limit", and names the open question: whether GPU simulation needs compute, which the OpenGL 4.5 RHI does not have yet.

What the RHI has today:

- `ShaderStage::Compute` blobs: `teserra_shaderc` compiles `.comp` files, but `validateShaderModuleDesc` rejects them because there are no compute pipelines ([RHI: shaders](../architecture/rhi.md#shaders)).
- Storage buffers, read-only in v1 (`BindingType::StorageBuffer`); the OpenGL backend binds them since #190.
- Instanced draws (`instanceCount`, `firstInstance`) and per-instance vertex steps, but no indirect draws.
- Implicit synchronization ([ADR-0005](0005-explicit-rhi-design.md)): the renderer never issues barriers, and the OpenGL mapping notes that `glMemoryBarrier` becomes necessary "once storage writes exist".

Every API the engine targets has compute: OpenGL since 4.3 (the engine requires 4.5, [ADR-0004](0004-opengl-45-dsa-first-backend.md)), Vulkan, D3D12 and Metal. The RHI scope already lists compute pipelines as future work.

Constraints that shape the answer:

- Gameplay must keep working without a GPU: tests, the null backend and headless servers run the scene without shaders.
- Particle features that already exist need the CPU: sub-emitters spawn from particle events, collision sweeps tiles and the `CollisionState` colliders, and `ParticleEmitter::fired` is read by game code.
- Nothing above the RHI may see a graphics API ([what must not leak](../architecture/rhi.md#what-must-not-leak-out-of-the-rhi)).

## Decision

### 1. The RHI gets compute pipelines (architecture change)

This adds a pipeline kind, a pass kind and two buffer abilities to the RHI. It does not change the existing API.

- **Pipelines.** `ComputePipelineDesc { shader, layout, debugName }` and `Device::createComputePipeline()`. The shader is a `ShaderModule` of `ShaderStage::Compute`, which `validateShaderModuleDesc` then accepts. `ComputePipelineHandle` is a separate handle type, so a compute pipeline cannot be bound in a render pass.
- **Writable storage buffers.** A new `BindingType::ReadWriteStorageBuffer`. `StorageBuffer` keeps its meaning, read-only. `teserra_shaderc` tells them apart from the SPIR-V `NonWritable` decoration and records the type in the `.tshader` reflection, so layouts built from reflection stay correct. Read-write bindings are visible to the compute stage only.
- **Indirect arguments.** A new `BufferUsage::Indirect` flag: a buffer that holds draw or dispatch arguments written on the GPU. Render passes gain `drawIndirect` and `drawIndexedIndirect(buffer, offset)`. The argument layouts are the ones that OpenGL, Vulkan, D3D12 and Metal share. OpenGL's indirect draws take no index buffer offset, so an indexed indirect draw needs its index buffer bound at offset 0 and counts any offset in `firstIndex`; validation reports other offsets. Where the OpenGL backend emulates the base instance, `gl_InstanceIndex` of an indirect draw counts from 0, because the first instance is in the buffer, out of the backend's reach.
- **Compute passes.** Command lists gain `beginComputePass()` and `endComputePass()`; a pass is named with a debug group, as render passes are. Inside one: `bindPipeline(ComputePipelineHandle)`, `bindGroup`, `pushConstants`, `dispatch(x, y, z)` and `dispatchIndirect(buffer, offset)`. Compute and render passes do not nest, and copies stay outside both, as they do now.
- **Synchronization stays implicit.** What a dispatch writes is visible to every later command. The OpenGL backend calls `glMemoryBarrier` after each dispatch whose pipeline layout has a read-write binding, with the bits for every kind of later read (shader storage, command, vertex attribute, index, uniform, buffer update, pixel buffer, texture update and client-mapped buffer). Dispatches that only read need no barrier. Ordering only the buffers that a later command reads would need a scan of the passes that follow; that waits until profiling shows the barriers cost something. A later Vulkan backend emits buffer barriers between passes, by the same scan it already plans for render passes. The renderer still issues no barriers, and no barrier API is added.
- **Limits.** `DeviceLimits` gains `maxComputeWorkgroupSize` (x, y, z), `maxComputeInvocationsPerWorkgroup`, `maxComputeWorkgroupsPerDimension` and `maxStorageBufferRange`. Their defaults are the OpenGL 4.3 minimums (1024, 1024, 64; 1024; 65,535; 16 MiB). There is **no "supports compute" flag**: every backend the engine targets has compute, so a flag would add a branch that is always taken.
- **Null backend.** It validates and records compute passes and dispatches like draws, so renderer tests can assert "this frame dispatched N groups with pipeline P". It does not run shaders. GPU results are tested in the OpenGL backend's integration tests, where a context exists.
- **Out of scope.** Storage textures, image load and store, async compute queues and explicit barriers stay future work.

### 2. GPU simulation is opt-in per emitter

- `ParticleEmitter` gains `simulation`, a `ParticleSimulation` of `Cpu` (the default) or `Gpu`. Scene files write it by name and default to `Cpu`, so existing scenes load unchanged.
- **What a GPU emitter supports:** emission by rate and bursts, the lifetime, speed, angle, size and color ranges, gravity and drag, world and local space, texture and blend, and the curves over life. Each curve is baked into a 64-sample table in a storage buffer when it changes.
- **What it does not support:** sub-emitters, collision with tiles or colliders, `fired`, and reading particles from the CPU. These depend on CPU-side particle state or on gameplay data that lives on the CPU.
- **The CPU path is the fallback.** A `Gpu` emitter runs on the CPU, with a warning logged once per emitter that names the feature, when:
  - it uses one of those features; or
  - the scene has no renderer, as in tests, the null backend and headless servers.

  The result looks the same and only the cost differs, so a scene never breaks because of where its particles run.
- **Gameplay must not depend on GPU particles.** Their positions are never read back, and they are not bit-identical across GPUs or with the CPU path. Replays and golden images use CPU emitters.

### 3. How the GPU path works

- **Data.** Each GPU emitter owns a pool of `maxParticles` slots in GPU-only storage buffers, one `vec4` a particle in each:
  - position and velocity;
  - age, lifetime, angle and spin.

  That is 32 bytes a particle, or 32 MB for one million. Each array is its own buffer, so one binding sees at most 16 MB for a million particles, within the guaranteed `maxStorageBufferRange` of 16 MiB; a pool holds at most 1,048,576 particles. Size and color come from the curves, not from the particle. (The first draft had a third `vec4` of seed and size, 48 bytes; the CPU path has no per-particle size or color, so nothing needs it.) A free list (an index stack with an atomic counter) and an alive list (double-buffered, with an atomic counter) sit beside the pool. The alive counter is laid out as `drawIndirect` arguments, so the CPU never learns how many particles live.
- **CPU work per frame.** The particle system advances emission time as it does now, and writes one small uniform block per GPU emitter: spawn count, transform, ranges, forces, curve table offsets and a random seed. This is constant work per emitter, whatever its particle count.
- **Compute work per frame.** One compute pass for all GPU emitters, recorded by the renderer before the sprite pass, in three dispatches:
  1. **Emit** pops free slots and initializes new particles.
  2. **Update** integrates and ages each particle. A dead particle goes back on the free list; a living one is appended to the next alive list.
  3. **Arguments** writes the draw arguments from the alive counter.

  Paused time gives a step of zero, so nothing moves.
- **Drawing.** One instanced `drawIndirect` per emitter: four vertices per instance, made in the vertex shader from `gl_VertexIndex`, with the particle read from its storage buffer. Particles in a GPU emitter are not sorted among themselves. That is invisible with additive blending, and acceptable for small alpha-blended particles.
- **Draw order.** The frame packet gains a `GpuParticleDrawItem` list. Like `TilemapChunkDrawItem`, it is drawn by layer: a GPU emitter draws **after the sprites of its layer** and under higher layers. Within a layer it does not interleave with individual sprites.
- **Shaders** are engine shaders in `engine/renderer/shaders/` (`particles_emit.comp`, `particles_update.comp`, `particles_args.comp`, `particles.vert`), built by the existing shader pipeline ([ADR-0017](0017-shader-pipeline.md)). Workgroups are 256 invocations, within every backend's minimum.

### 4. The 1,000,000-particle target

- `teserra_perf_baseline` gains a `gpu_particles` scene: one million live additive particles, a few pixels each, at 1920×1080. It is measured on the reference desktops, and the results go into `benchmarks/README.md`.
- **Budget:**
  - GPU simulation (all three dispatches) ≤ 1.0 ms;
  - CPU cost per GPU emitter ≤ 5 µs, independent of its particle count;
  - the whole frame at ≥ 60 FPS;
  - zero heap allocations in a steady frame.
- **Why the target is reachable:** a frame reads and writes the 48 MB pool about once, about 100 MB of traffic. The RTX 3080 of the reference machine moves about 760 GB/s, so that is roughly 0.15 ms of bandwidth. Drawing is one million small quads, bound by fill rate and overdraw, which the demo keeps small.
- **The documented CPU limit, for #595's acceptance:** the CPU path stays the default and is right for up to about 100,000 particles (about 1.2 ms). Past that, extraction and the vertex upload, not the simulation, are what limit it.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| Stay on the CPU, with SIMD and the job system | Simulation would scale with cores, but extraction, sorting and a 112 MB vertex upload a frame would not. It would still miss the 1,000,000-particle target by an order of magnitude. Worth doing later for the CPU path, as an optimization behind the same component. |
| OpenGL transform feedback | It exists only in OpenGL, and Vulkan has it only as an extension meant for emulating OpenGL. It would leak a backend-specific feature into the RHI and be thrown away with the Vulkan backend. |
| Ping-pong float textures updated by fragment shaders | It works without compute but needs render-to-float-texture tricks: emission into free texels has no atomics, so pools fragment and every slot is processed even when dead. It also needs storage or float render targets the RHI does not expose. It is more complex than compute and slower at the target size. |
| GPU-only particles (remove the CPU path) | Tests, headless servers and the null backend would lose particles. Sub-emitters, collision and `fired` would need GPU readback, which adds a frame of latency and stalls. The CPU path is already correct and fast enough for most games. |
| Explicit barriers in the RHI alongside compute | It contradicts [ADR-0005](0005-explicit-rhi-design.md)'s v1 rule that backends derive hazards. Storage writes are visible from the read-write bindings, so the backend has what it needs. Explicit barriers stay with a future render graph. |
| A "supports compute" device flag | Every target API has compute, so the flag would always be true and only add untested branches. |
| GPU particles sorted with individual sprites | That needs the GPU's particles in the CPU sort, so a readback or a GPU sort of the whole sprite list. Drawing by layer, as tilemap chunks already do, keeps the sprite path unchanged. |

## Consequences

**Positive**

- The RHI gains compute, which other work also needs: GPU culling, tile lighting, and post effects that read whole buffers. It is designed once, against all four target APIs.
- One million particles become possible without changing how CPU particles behave, cost or load.
- An emitter can switch with one field. A wrong choice degrades to the CPU path with a warning; nothing fails.
- #595's acceptance is met either way: by the demo within the budget, and by the documented CPU limit above.

**Negative / costs**

- Two simulations of the same emitter model must stay in step: the CPU code and the compute shaders. A shared test scene renders both and compares them within a tolerance in the OpenGL integration tests.
- GPU particles are not deterministic across GPUs and cannot be read by gameplay.
- Within their layer, GPU emitters draw over all sprites of that layer, not between them.
- The OpenGL backend must track which buffers compute passes wrote, to place `glMemoryBarrier` calls. A missed barrier shows up as flicker, so the integration tests cover each kind of read after a write.

**Follow-up work** (separate PRs, in this order)

1. RHI: compute pipelines, read-write storage bindings, indirect draws and dispatches, the new limits, null and OpenGL backends, validation, `rhi.md` (scope table, binding types, OpenGL mapping).
2. Shader pipeline: the `NonWritable` reflection in `teserra_shaderc` and the `.tshader` format version bump. Done in the first PR, because the RHI's validation compares layouts with that reflection.
3. Renderer: `GpuParticleDrawItem`, the particle compute pass and draw, the engine shaders, and `renderer.md`.
4. Scene: `ParticleEmitter::simulation`, the fallback and its warnings, the scene file field, the prelude, the particles example, and the CHANGELOG.
5. `teserra_perf_baseline --scene gpu_particles` and its numbers in `benchmarks/README.md`.

## Revisit if

- The `gpu_particles` scene misses the budget on the reference desktops for a reason other than fill rate.
- Games need GPU particles to collide with the world. Depth- or distance-field collision would then be worth an ADR of its own.
- A platform without compute becomes a target. None of the platforms the engine targets today lacks it.
- The Vulkan backend's barrier scan cannot place compute barriers implicitly without serious cost. That would be a reason for a render graph with explicit dependencies.
