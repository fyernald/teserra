# Threading

How Teserra uses threads: what runs on the main thread, what runs in jobs, and how shared state is guarded. Decision record: [ADR-0029](../adr/0029-job-system.md). Related: [memory and performance](memory-and-performance.md), [ECS](ecs.md#systems-and-scheduling), [renderer](renderer.md).

## Model

One **main thread** runs the frame: it polls the window, updates input, runs the scene's systems phase by phase, extracts render data, records and submits GPU commands, and presents. A **job system** (`teserra::JobSystem`, in `teserra_core`) gives that frame more cores: a fixed pool of worker threads takes small jobs from one queue, and the main thread hands work to it and waits for the result inside a step of the frame. Nothing runs on a worker across frames, so every frame starts and ends with the workers idle and the world in one consistent state.

```
main thread   | poll | input | Update ─ parallelFor ─ wait | ... | Extract ─ parallelFor ─ wait | render | present |
worker 0      |               [slice][slice]                       [slice][slice]
worker 1      |               [slice][slice]                       [slice]
```

- **Data-parallel, not shared-state-parallel.** A `parallelFor` gives each call its own slice `[first, last)` of the items; the k-th slice starts at `begin + k * grain`, so it writes the k-th output slot and nothing else. Results are merged on the calling thread after `wait()`, in slice order, so the output is the same with any number of workers.
- **Locks guard queues and services, never per-item work.** The job queue is a ring buffer guarded by a `std::mutex`, always taken with `std::lock_guard` (`std::unique_lock` only where the `std::condition_variable` that parks idle workers waits on it). Services that jobs may call guard their state the same way. A lock inside a per-item loop is a design bug: split the output instead.
- **Waiting helps.** `wait()` runs queued jobs until its group is done, so the main thread is never idle while work remains, and a job that waits for jobs of its own cannot deadlock the pool.
- **No allocation per job.** Jobs are stored in place (trivially copyable callables of at most `JobSystem::kMaxJobSize` bytes); the ring is allocated once. A full ring runs the job inline.

## The job system

```cpp
JobSystem& jobs = app.jobs();                     // owned by the App; AppConfig::workerThreads

jobs.parallelFor(0, items.size(), 1024, [&](usize first, usize last) {
    for (usize i = first; i < last; ++i) { out[i] = transform(items[i]); }
});

WaitGroup group;
jobs.submit(group, [&chunk] { chunk.rebuildMesh(); });
jobs.wait(group);
```

- **Workers:** `std::jthread`s, hardware threads minus one by default (the main thread is the remaining one). `0` runs every job inline on the submitting thread, which is exactly the single-threaded engine: use it to rule threading out when debugging. The debug UI's **Jobs** window shows each worker's load and changes the count between frames.
- **Grain:** the items per job. Pick it so one slice takes at least ~10 µs; a job costs about 0.2 µs ([ADR-0029](../adr/0029-job-system.md#measurements)). Slices of 256–4 096 items suit per-entity loops. Waking sleeping workers costs a few hundred microseconds once per burst, so loops under about a millisecond of work gain little.
- **Idle workers** check the queue for 50 µs after their last job before they sleep on the condition variable, so consecutive `parallelFor`s in a frame don't pay the wake-up each time.
- **Failure:** jobs must not throw. An exception that leaves a job on a worker ends the program (`std::terminate`), the same as on the main thread under the [error-handling policy](../adr/0016-error-handling-policy.md).

## Parallel systems

A system marked `.parallel()` may run on a worker, at the same time as the other parallel systems of its phase (#355):

```cpp
level.systems().add(ecs::Phase::Update, "steer", steer).reads<Target>().writes<Velocity>().parallel();
level.systems().add(ecs::Phase::Update, "animate", animate).writes<SpriteRenderer>().parallel();
```

- **Waves.** In the phase's order, consecutive parallel systems join one wave while none of them writes what another reads or writes (components or resources) and none is ordered against another with `before()`/`after()`. A wave runs on the workers and the main thread; the next wave starts when it has finished. A system without `.parallel()` is a wave of its own and runs on the main thread. `Schedule::waves(phase)` lists them.
- **Same result.** Each system records into its own `Commands`, and the buffers are applied after the phase in the systems' order, so the world ends the phase exactly as when the systems run one by one (tested).
- **On any number of workers** (#605): a scene's state does not depend on how many workers run it, as long as its systems keep three rules. A system that draws random numbers keeps its own `Random::stream()`, not a shared generator. A system that splits a sum or another reduction over `parallelFor()` writes one slot per slice and adds the slots in slice order, and without a job system runs the same slices one after another, so a float total rounds the same way. Nothing depends on which thread ran what (no thread ids or timings in the result). `engine/scene/tests/determinism_test.cpp` runs a scene that collides, sends events, destroys and spawns entities without a job system and on 0, 1, 2 and 8 workers for 300 frames, and checks that every frame's state hashes the same.
- **The promise.** A parallel system touches only what it declared, plus thread-safe services: no audio, no asset loading, no App calls, nothing captured by reference that another system writes. It may not create entities (`commands().create()` changes the entity table the others read; asserted); destroying, adding and removing through commands is fine. Mark a system parallel only when it keeps this promise; leave it off when unsure.
- **Turning it off.** `Schedule::setParallel(false)` (or the Jobs window's **Parallel systems** checkbox for the App's active scene) runs every system one by one; `--workers 0` runs everything on the main thread.
- Before a wave, the schedule creates the component pools its systems declared, because a view creates a missing pool, which would change the world while other systems read it.

## What runs where

| Thread | What |
|---|---|
| Main thread only | Window, events and `Input` (the OS requires it); the RHI device and every command list (one OpenGL context); the App, `SceneManager` and scene lifetimes; structural ECS changes (`spawn`, `add`, `remove`, `despawn`) and applying `Commands`; loading and unloading assets; audio; the debug UI |
| Any thread, jobs included | `JobSystem::submit()`, `wait()`, `parallelFor()`; logging; copying and dropping `Asset<T>` handles; reading components and resources the job's system declared, writing only its own slice |

### Services, one by one

The audit of #354. "Main thread" means the thread that created the service, which for the App's services is the main thread; the ones marked *asserted* check it with `TESERRA_ASSERT`.

| Service | Threads | Guarded by |
|---|---|---|
| `JobSystem` | Any thread; `setWorkerCount()` only on the creating thread, with no job running (asserted) | One `std::mutex`, `std::lock_guard` |
| Logging (`TESERRA_LOG_*`, `log::` functions) | Any thread | spdlog's sinks; category registration under a `std::mutex` |
| Assert handler (`setAssertHandler()`) | Any thread | Atomic pointer |
| `debugui::LogBuffer` | `push()` from any thread (the log's callback runs on the logging thread); drawing on the main thread | A `std::mutex`, `std::lock_guard` |
| `assets::AssetRegistry` | `load()`, `loadAsync()`, `finishLoads()`, `waitForLoads()`, `reload()`, `reloadChanged()`, `endFrame()`, `registerLoader()`, `setFallback()` on the main thread (asserted); `forEach()` on the main thread. Its loading thread, started by the first `loadAsync()`, reads files and calls the loaders' `prepare()` ([assets.md](assets.md#background-loading)) | The queue between the two threads: a `std::mutex`, never held while a file is read |
| `assets::MountTable` | Reads from any thread; `mount()`, `mountPack()`, `overlay()`, `unmount()` from any thread, waiting for the reads that run | A `std::shared_mutex`; each pack has a `std::mutex`, since it is read at one position |
| `assets::Asset<T>` | Copy, move and destroy from any thread; `isReady()`, `get()`, `id()`, `version()` from jobs while nothing loads or unloads (the frame guarantees it: no load or unload runs during a `parallelFor`) | Reference counts, the list of unreferenced assets and the slot table under a `std::mutex`, `std::lock_guard`; never held while an asset is created or destroyed |
| `audio::AudioEngine` | Main thread (`play()`, `update()` asserted); systems reach it through the `audio::Audio` resource with `writesResource<audio::Audio>()` | miniaudio guards its own mixing thread |
| `ecs::World`, `SystemContext` | Structural changes and applying `Commands` on the main thread; `.parallel()` systems and jobs inside a system read and write the components their system declared (a job only its own entities) | Declared access (`reads<T>()`, `writes<T>()`); pool locks are atomic |
| `ecs::Events<E>` | The systems that declare `sendsEvents<E>()` / `readsEvents<E>()`; not from jobs | Declared access |
| `physics::World2D` | One thread at a time, which may be a job; its queries (`raycast()` to `overlap()`) on any number of threads while none changes it. Worlds are created and destroyed on one thread. Its steps submit jobs of their own ([physics.md](physics.md#threads)) | — |
| `renderer::DebugDrawList` | The systems that declare `writesResource<DebugDrawList>()`; a job collects its shapes in its own slice and the system adds them after `wait()` | Declared access |
| `renderer::Renderer`, `rhi::Device`, command lists | Main thread (the OpenGL device asserts it) | — |
| `platform::Platform`, `Window`, `Input` | Main thread (window functions asserted) | — |
| `debugui::DebugUi` and its windows | Main thread | — |
| `engine::App` | Created, run and destroyed on the main thread | — |

A job must not call a main-thread service. If it needs one, it records what to do in its own slice and the system acts on it after `wait()`, on the main thread.

## Future

Vulkan allows recording command buffers on several threads; the job system is what will drive that. `std::jthread`, `std::mutex` and `std::condition_variable` behave the same on Windows and Linux. Per-worker queues with work stealing are the next step if a benchmark shows the shared queue contending (see ADR-0029's *Revisit if*).
