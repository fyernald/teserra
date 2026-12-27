# Benchmarks

Catch2 micro-benchmarks ([benchmarking policy](../docs/architecture/memory-and-performance.md#benchmarking-policy)). They build only with `TESERRA_BUILD_BENCHMARKS=ON`, in Release:

```sh
cmake --preset windows-msvc-bench
cmake --build --preset windows-msvc-bench
build/windows-msvc-bench/benchmarks/teserra_ecs_bench "[ecs]" --benchmark-samples 50
build/windows-msvc-bench/benchmarks/teserra_core_bench "[arena]" --benchmark-samples 50
build/windows-msvc-bench/benchmarks/teserra_scene_bench "[scene]" --benchmark-samples 50
build/windows-msvc-bench/benchmarks/teserra_core_bench "[jobs]" --benchmark-samples 50
build/windows-msvc-bench/benchmarks/teserra_sprite_bench "[sprites]" --benchmark-samples 50
build/windows-msvc-bench/benchmarks/teserra_physics_bench "[physics]" --benchmark-samples 50
```

Benchmarks are tagged `[!benchmark]`, so a plain run lists nothing; select them by tag (`[ecs]`, `[arena]`, `[jobs]`) or by name. Compare numbers only from the same machine. The `Benchmarks` workflow runs them on CI for reference, but CI runners are too noisy for thresholds.

## Every benchmark on one machine

`tools/scripts/run_benchmarks.py` runs every `teserra_*_bench` program of the build directory and writes one Markdown report: a table of the machine (CPU, memory, GPU and driver, OS, compiler, build type, commit) and a table of mean times with their 95 % confidence interval per program. This is how a machine's numbers (the desktops and the laptop of #351) are collected and pasted here:

```sh
cmake --preset windows-msvc-bench && cmake --build --preset windows-msvc-bench
python tools/scripts/run_benchmarks.py --out results-<machine>.md
python tools/scripts/run_benchmarks.py --samples 10 --only core,ecs     # a quick look at some of them
```

`--only` and `--skip` take words that part of a program's name must contain. A program that fails (the renderer benchmarks need a GPU and a window) is listed as failed and the others still run. The report says so when the build is not a Release one, as Debug numbers are not comparable.

## Frame times of whole scenes

The micro-benchmarks above time one piece in a loop. The frame-time baseline (#581) times whole frames of a running game: `examples/perf_baseline` builds one reference scene, warms it up (a number of frames and a number of seconds, so particles reach their steady count), and measures the frame times of a stretch with vsync off, in a real window, through the same path a game takes: systems, collision, UI layout, extraction, sprite, tilemap, light and UI passes and present.

| Scene | What it does |
|---|---|
| `idle` | An empty scene: the cost of the loop itself |
| `sprites` | N sprites in four layers, each spinning every frame |
| `bodies` | N colliders with a sprite each, bouncing inside a box: the collision system finds the pairs every frame |
| `particles` | A fountain that keeps N particles alive |
| `gpu_particles` | The same fountain on the GPU path (ADR-0043), with smaller sparks, in a 1920 x 1080 window |
| `tilemap` | A map of N x N tiles in two layers (a full ground, decor on about one tile in seven) under a camera that pans over it, so chunks come into view and leave it |
| `ui` | N widgets in a grid over the screen: buttons with a label, progress bars that drain every frame, sliders and labels |
| `lights` | N flickering point lights over a dark ground of sprites |
| `combined` | A busy game frame: N sprites and N particles, N/4 bodies, N/20 lights and N/50 widgets over a 128 x 128 map |

The benchmark preset builds `teserra_perf_baseline` without the other examples (`TESERRA_BUILD_BENCHMARKS` builds `examples/perf_baseline` when `TESERRA_BUILD_EXAMPLES` is off):

```sh
cmake --preset windows-msvc-bench && cmake --build --preset windows-msvc-bench
python tools/scripts/run_perf_baseline.py --out perf-<machine>.md      # every scene, one Markdown report
python tools/scripts/run_perf_baseline.py --only sprites --measure 300  # some of them
build/windows-msvc-bench/examples/perf_baseline/teserra_perf_baseline --scene sprites --count 10000
```

The report has the machine table of `run_benchmarks.py` and one row per scene and count: what was drawn (sprites, or tiles in `tilemap`, UI quads in `ui`, lights in `lights` and the GPU pools' particle slots in `gpu_particles`, since only the GPU knows how many are alive), the average, median, 99th percentile and worst frame time in milliseconds, and the FPS. Run it in a Release build on an idle machine, with the power plan on high performance, and compare numbers from the same machine only. Debug numbers are flagged in the report and mean nothing. The tables of the reference machine and of the desktops are pasted below when they exist; the budgets they are held to are the next step of #581.

## Reference machine

The numbers in the docs and in optimization PRs come from this machine unless a PR says otherwise.

| | |
|---|---|
| CPU | AMD Ryzen 7 5700X, 8 cores / 16 threads, 3.4 GHz base |
| RAM | 32 GB |
| GPU | NVIDIA GeForce RTX 3080, driver 617.42 (32.0.16.1742) |
| OS | Windows 10 Pro 22H2 (10.0.19045) |
| Compiler | MSVC 14.51 (Visual Studio 18), Release (`windows-msvc-bench`) |

## Core (`core/linear_arena_bench.cpp`)

`LinearArena` (#136), 50 samples, mean on the reference machine. Each benchmark builds one frame's transient containers from 5,000 ids: fresh `std::vector`s, reused `std::vector`s (cleared), `std::pmr` containers on a `LinearArena` reset per frame, or on a `std::pmr::monotonic_buffer_resource` released per frame.

| Benchmark | What it measures | Fresh | Reused | Arena | Monotonic |
|---|---|---|---|---|---|
| grid of per-cell lists | 1,024 lists of about 5 ids filled and read, O(ids + cells) | 252 µs | 10.2 µs | 57.5 µs | 56.2 µs |
| collect and sort | 2,500 of 5,000 ids collected into one list and sorted, O(n log n) | 20.7 µs | 18.6 µs | 21.9 µs | 23.2 µs |

## Collision (`scene/collision_bench.cpp`)

A survivors-like crowd (#391): 5,000 enemies (0.7 units, on a layer that ignores other enemies) in a ring 3 to 25 units around a player, and 200 bullets, all circling the player a little every frame so the density stays constant. 30 samples, mean, Desktop A (i7-14700KF, Release):

| Benchmark | Sort and sweep along x (to 0.3.2) | Uniform grid, 2-unit cells (#390) |
|---|---|---|
| move + PostUpdate (transforms and collisions) | 0.80 ms | 0.41 ms |
| 100 radius queries of 2 units, enemy mask | n/a | 0.24 ms |

`teserra_scene_bench "[collision]"`.

`pushOutOfTiles` (#480): 200 boxes of 0.6 x 0.4 units under a new wall, reach 2, take 0.82 ms (about 4 µs a box) on the reference machine.

## Sprite animation (`scene/animation_bench.cpp`)

10,000 `SpriteAnimation`s on a four-frame sheet, half looping, half ping-pong (#416). 50 samples, mean, Desktop A (Release): the animation system alone, **199 µs** a frame. `teserra_scene_bench "[animation]"`.

With clips (#437), reference machine, runs alternated with the build before it: the frame-strip case 0.37 ms (0.36 ms before), and 10,000 playing a clip with per-frame durations **0.47 ms**.

## Tweens (`scene/tween_bench.cpp`)

10,000 entities with ping-pong and looping tweens (#428), 50 samples, mean on the reference machine: the tween system alone takes **0.37 ms** a frame with one scale track each, **1.04 ms** with position, scale and rotation tracks each. `teserra_scene_bench "[tween]"`.

## UI layout (`scene/ui_bench.cpp`)

1,000 nested rects, 100 chains of 10 with clips (#431), 50 samples, mean on the reference machine: **0.17 ms** a frame. A frame of 200 widgets (buttons, sliders, progress bars, nine-slice panels; systems and extraction, #432): **0.06 ms**. `teserra_scene_bench "[ui]"`.

## Particles (`scene/particles_bench.cpp`)

10,000 live particles in 20 emitters of 500, kept steady by emission (#408). 50 samples, mean, Desktop A (i7-14700KF, Release): a frame's simulation (PostUpdate: transforms and particles) **19.9 µs**; their extraction into sprite items **98.0 µs**. `teserra_scene_bench "[particles]"`.

## GPU particles (`renderer/gpu_particles_bench.cpp`, `scene/particles_bench.cpp`, `gpu_particles` scene)

The 1,000,000-particle target of [ADR-0043](../docs/adr/0043-gpu-particle-simulation.md) and #595, and its budget:

| What | Budget | How it is measured |
|---|---|---|
| GPU simulation, the three compute dispatches of a frame | ≤ 1.0 ms | `teserra_renderer_bench "[gpu_particles]"`: one pool of 1,000,000 live additive particles at 1920 × 1080, from the timer queries of the "GPU particles" debug group (the draw is in "Sprites"). Needs a GPU. |
| CPU cost of a GPU emitter, whatever its particle count | ≤ 5 µs | `teserra_scene_bench "[particles][gpu]"`: 20 GPU emitters of 50,000 particles, their PostUpdate and Extract on the null device; divide by 20. |
| The whole frame | ≥ 60 FPS | `teserra_perf_baseline --scene gpu_particles --count 1000000`, or `run_perf_baseline.py`, which runs it with 100,000 and 1,000,000. |
| Heap allocations in a steady frame | 0 | The tests: `teserra_renderer_tests "[particles][allocation]"` and `teserra_scene_tests "[particles][gpu][allocation]"`. |

Measured on the reference machine at 2894ed6 (Release, MSVC 19.44, driver 621.47, high performance power plan), three runs of each command; "worst" is the worst of the three:

| What | Budget | Mean of the runs | Worst run | Within budget |
|---|---|---|---|---|
| GPU simulation of 1,000,000 particles | ≤ 1.0 ms | **0.32 ms** | 0.32 ms | yes, 68 % under |
| CPU cost of a GPU emitter (PostUpdate 5.64 µs and Extract 2.92 µs for 20) | ≤ 5 µs | **0.43 µs** | 0.43 µs | yes, 91 % under |
| Whole frame, 1,000,000 particles | ≥ 60 FPS (16.7 ms) | **1.74 ms** (575 FPS) | 1.74 ms; slowest single frame 3.01 ms | yes, 90 % under |
| Heap allocations in a steady frame | 0 | **0** | 0 | yes |

Drawing the million particles (the "Sprites" group of the renderer benchmark) takes another 0.98 ms of GPU time. The whole frame of 100,000 particles takes 0.51 ms, its slowest 1.01 ms. The other desktop and the laptop (#357) are not measured yet.

The CPU path stays the default; it is right for up to about 100,000 particles (about 1.2 ms of simulation and extraction on Desktop A), and past that extraction and the vertex upload, not the simulation, limit it.

## 2D lights (`renderer/lights_bench.cpp`)

1920 × 1080 with the light buffer at half size, over 720 lit sprites in a view 20 world units tall; every light has radius 1, so it spans about a tenth of the view's height (#434). Reference machine, Release, means of 200 frames (GPU timer queries per debug group):

| Frame | GPU: `Lights` | GPU: `Light apply` | GPU: sprite pass | CPU: record and submit |
|---|---|---|---|---|
| Unlit | - | - | 0.03 ms | 0.13 ms |
| Dark ambient, no lights | 0.005 ms | 0.03 ms | 0.07 ms | 0.14 ms |
| 1,000 lights | 0.05 ms | 0.03 ms | 0.12 ms | 0.13 ms |
| 5,000 lights | 0.23 ms | 0.02 ms | 0.29 ms | 0.13 ms |

The sprite pass includes the two groups. Extracting flickering lights (culling, flicker and the draw items) takes **26 µs** for 1,000 and **125 µs** for 5,000 (50 samples, mean). The other machines (#357) are not measured yet. `teserra_renderer_bench "[lights]"`.

## Sprite batcher (`renderer/sprite_batcher_bench.cpp`)

The batcher's CPU work for the scene of `examples/sprite_stress` (#559): 10 000 sprites of random size, rotation and color with 16 textures on two layers, one in ten emissive. CPU only; it links `teserra_renderer` alone. 100 samples, mean, Ryzen 7 5700X with MSVC 19.44 (Visual Studio 2022 17.14), Release: not the reference compiler, so compare the columns, not other tables.

| Benchmark | Before #559 | After #559 | After #561 |
|---|---|---|---|
| `prepare`: sort and batch | 0.61 ms | 0.61 ms | 0.26 ms |
| `prepare`, emissive last (a lit scene) | 0.83 ms | 0.83 ms | 0.27 ms |
| `writeVertices`: four vertices per sprite | 1.53 ms | 0.34 ms | 0.32 ms |
| `prepare` and `writeVertices` | 2.19 ms | 0.94 ms | 0.58 ms |

`writeVertices` used to multiply the full world matrix for each corner and round each color byte with `std::lround`, a library call with MSVC. Now each sprite's two axes are computed once and each corner is two multiply-adds, and the rounding is inline; a test checks both against the old formulas. `prepare` sorted with `std::sort`, and with emissive last its comparator read each sprite's flag, a cache miss per comparison; now it is a stable radix sort on the keys, with the flag stored next to them (#561). This is the baseline instanced sprites (#138) has to beat.

## Post-processing (`renderer/post_bench.cpp`)

A 1920 x 1080 frame of 720 sprites, one in seven bright enough to bloom, with an HDR scene target (#435). Reference machine, Release, means of 200 frames (GPU timer queries per debug group); the other effects off in each row:

| Effect | GPU time |
|---|---|
| Bloom, 5 levels | 0.33 ms |
| Color grade | 0.05 ms |
| Vignette | 0.03 ms |
| Lens: aberration, 4 shockwaves and 3 heat hazes | 0.06 ms |
| Bloom, color grade and vignette (`Post process`) | 0.41 ms |
| All four (`Post process`) | 0.44 ms |

With an LDR scene target the first three take 0.39 ms and all four 0.44 ms. The composite takes 0.02 ms with or without tone mapping; the HDR target itself adds about 0.01 ms to the sprite pass. Bloom's cost follows the resolution, not the scene. The other machines (#357) are not measured yet. `teserra_renderer_bench "[post]"`.

## Flow fields (`scene/flow_field_bench.cpp`)

Grids with 3 × 3 obstacles over about an eighth of the cells, one goal in the middle (#439). Reference machine, Release, means of 100 samples:

| Case | One thread | Job system |
|---|---|---|
| Build 128 × 128 | 1.2 ms | 0.74 ms |
| Build 256 × 256 | 4.8 ms | 3.0 ms |
| 5,000 agents sample a 128 × 128 field | 187 µs | 45 µs (512 a job) |

The search itself runs on one thread; only the directions use the workers. `AsyncFlowField` runs the whole build on a worker, so a frame does not wait for it. The other machines (#357) are not measured yet. `teserra_scene_bench "[flow_field]"`.

## Crowds (`scene/crowd_bench.cpp`)

5,000 agents piled within 14 units of a target (#459). Reference machine, Release, means of 100 samples:

| Case | Time |
|---|---|
| Add every body and build the grid | 0.15 ms |
| Steering and separation of all, one thread | 1.56 ms |
| Steering and separation of all, job system (256 a job) | 0.23 ms |
| Congestion into a 64 × 64 nav grid | 0.05 ms |
| Flow field over the priced 64 × 64 grid | 0.32 ms |

Reading the cells' extra costs made a flow field's build 5 to 10 % slower on one thread than before #459 (128 × 128: 1.17 ms to about 1.26 ms). `teserra_scene_bench "[crowd]"`.

## Navigation (`scene/navigation_bench.cpp`)

The city of `examples/navigation` (#586): 500 agents with targets of their own on a 64 × 36 grid of blocks, five gates that step a cell every 24 frames (which sends every agent searching again), searches through one `PathQueue` with batches of at most 128, and avoidance on the job system. A frame is what the frame's thread does: following, avoidance, moving against the walls and starting the searches; the searches themselves run on the workers.

Not yet measured on the reference machine. On a 4-core cloud Linux machine (GCC, Release, built by hand) one frame took 0.28 ms on average (50 samples); over a minute of frames, with about 1,400 searches a second, the slowest took 2.0 ms. `teserra_scene_bench "[navigation]"`.

## Navigation meshes (`scene/nav_mesh_bench.cpp`)

A 128 × 128 grid with scattered 3 × 3 obstacles (the flow field benchmark's), its navigation mesh for agents of radius 0.3 (#586, [ADR-0042](../docs/adr/0042-navigation-meshes.md)), and 100 searches from near one corner to near the other, on the mesh and on the grid.

Not yet measured on the reference machine. On a 4-core cloud Linux machine (GCC, Release, built by hand):

| Case | Mean |
| --- | --- |
| Build the mesh from the grid | 3.41 ms |
| 100 searches on the mesh | 1.32 ms |
| 100 searches on the grid (`PathFinder`, smoothed) | 31.5 ms |

`teserra_scene_bench "[navmesh]"`.

## Scene (`scene/extraction_bench.cpp`)

Render extraction of 10,000 `SpriteRenderer`s, all in view, sharing one texture (#339): the Extract phase only. Not yet measured on the reference machine; on a laptop (Intel Core with UHD Graphics, Release) it took 290-550 µs depending on the CPU's clock, and holding textures as `Asset<Texture>` cost +1.6 % to +2.3 % against raw handles (medians of 10 alternating runs).

## Job system (`core/job_system_bench.cpp`)

`JobSystem` (#353, [ADR-0029](../docs/adr/0029-job-system.md#measurements)), 50 samples, mean, on **Desktop A** (Intel Core i7-14700KF, 8 P + 12 E cores, 28 threads, 32 GB, RTX 4090, Windows 11). `parallelFor` items cost about 140 ns each, grain 1,024; each sample is one call, so it includes waking the workers. The reference machine's row is still to be filled in (#357).

| Workers | 1,000 empty jobs | 10,000 items | 100,000 items | 1,000,000 items |
|---|---|---|---|---|
| 0 (serial) | 35 µs | 1.48 ms | 15.0 ms | 138 ms |
| 1 | 130 µs | 0.82 ms | 7.51 ms | 72.5 ms |
| 2 | 231 µs | 0.72 ms | 5.23 ms | 48.1 ms |
| 4 | 292 µs | 0.80 ms | 3.19 ms | 28.8 ms |
| 8 | 183 µs | 0.86 ms | 2.28 ms | 16.2 ms |
| 27 (default) | 161 µs | 0.67 ms | 1.85 ms | 12.2 ms |

## Profiler (`core/profiler_bench.cpp`)

The engine profiler's overhead (#369, [ADR-0030](../docs/adr/0030-engine-profiler.md)), 50 samples, mean, Desktop A: 2,000 zones (1,000 nested pairs) recorded and collected by `endFrame()` take 85.6 µs (43 ns per zone); with recording off, 3.3 µs (1.6 ns per zone).

## Parallel systems (`ecs/parallel_systems_bench.cpp`)

Eight `.parallel()` systems that each write their own component of 100,000 entities (about 22 ns of arithmetic per entity), one wave (#355). 50 samples, mean, Desktop A (i7-14700KF, 28 threads).

| | One by one | 1 worker | 2 | 4 | 8 | 27 |
|---|---|---|---|---|---|---|
| Time | 18.0 ms | 17.7 ms | 13.2 ms | 9.2 ms | 6.5 ms | 5.3 ms |
| Speedup | 1× | 1.0× | 1.4× | 2.0× | 2.8× | 3.4× |

The job statistics show the work split evenly (with 1 worker, the main thread and the worker each ran half the systems), so the low gain with few workers comes from where Windows places the threads on this hybrid CPU: a worker on the main thread's hyperthread sibling or on an E-core runs this compute-bound loop at about half speed. Eight systems cap the speedup at 8×.

## Many entities (`scene/many_entities_bench.cpp`)

Whole frames of a busy scene without a window or a GPU (#357): 20,000 sprites with a collider each move and bounce inside a field, pulse in color and collide with each other, and are extracted for drawing. The two game systems (movement and color) are `.parallel()` and run in one wave; the engine's transforms, collisions and extraction run as they do in a game. The frame runs one by one, then on 1, 2, 4, 8 and all workers, so the gain of the parallel systems shows next to the work that stays on the main thread. `examples/perf_baseline` times the same kind of scene in a window (the `bodies` scene).

```sh
build/windows-msvc-bench/benchmarks/teserra_scene_bench "[many]" --benchmark-samples 50
```

The tables of the desktops and the laptop are pasted here when they are run.

## Rigid bodies (`physics/world2d_bench.cpp`, `scene/physics_bench.cpp`)

`teserra_scene_bench "[physics]"` (#982): crates piled up in a pit that never sleep. The step is a whole `FixedUpdate` of the scene: the solver and keeping the components in line with it. The solver alone, by worker count, is in [physics.md](../docs/architecture/physics.md#cost).

| Bodies | Step, calling thread only | Step, 7 workers | `PostUpdate` (transforms) |
|---|---|---|---|
| 1,000 | 0.79 ms | 0.42 ms | 0.03 ms |
| 5,000 | 4.55 ms | 1.96 ms | 0.11 ms |

## ECS (`ecs/ecs_bench.cpp`)

Baseline from #114, 50 samples, mean on the reference machine:

| Benchmark | What it measures | Mean |
|---|---|---|
| create 100k | `World::create()` x 100 000 | 1.42 ms |
| destroy 100k | `World::destroy()` x 100 000; half have three components | 1.92 ms |
| destroy 100k, 32 types | `World::destroy()` x 100 000 in a world with 32 component types, each entity with 3 (#145); varies about 20% between runs | 8–10 ms |
| iterate Position | a one-component view over 100 000 | 538 µs |
| iterate Position, Velocity, Health | a three-component view over 100 000, writing one | 1.10 ms |
| add + remove Selected x 10k | a tag added to 10 000 of 100 000 entities, then removed | 162 µs |
| iterate Position with Velocity (50%) | a two-component view, the second on half of 100 000 | 412 µs |
