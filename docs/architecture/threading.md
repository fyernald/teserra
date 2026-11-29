# Threading

How Teserra uses threads: what runs on the main thread, what runs in jobs, and how shared state is guarded. Decision record: [ADR-0029](../adr/0029-job-system.md). Related: [memory and performance](memory-and-performance.md), [ECS](ecs.md#scheduling), [renderer](renderer.md).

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
| `assets::AssetRegistry` | `load()`, `reload()`, `reloadChanged()`, `endFrame()`, `registerLoader()`, `setFallback()` on the main thread (asserted); `forEach()` on the main thread | — |
| `assets::Asset<T>` | Copy, move and destroy from any thread; `isReady()`, `get()`, `id()`, `version()` from jobs while nothing loads or unloads (the frame guarantees it: no load or unload runs during a `parallelFor`) | Reference counts, the list of unreferenced assets and the slot table under a `std::mutex`, `std::lock_guard`; never held while an asset is created or destroyed |
| `audio::AudioEngine` | Main thread (`play()`, `update()` asserted); systems reach it through the `audio::Audio` resource with `writesResource<audio::Audio>()` | miniaudio guards its own mixing thread |
| `ecs::World`, `SystemContext` | Structural changes and `Commands` on the main thread; a job inside a system reads and writes the components its system declared, each job its own entities | Declared access (`reads<T>()`, `writes<T>()`) |
| `ecs::Events<E>` | The systems that declare `sendsEvents<E>()` / `readsEvents<E>()`; not from jobs | Declared access |
| `renderer::DebugDrawList` | The systems that declare `writesResource<DebugDrawList>()`; a job collects its shapes in its own slice and the system adds them after `wait()` | Declared access |
| `renderer::Renderer`, `rhi::Device`, command lists | Main thread (the OpenGL device asserts it) | — |
| `platform::Platform`, `Window`, `Input` | Main thread (window functions asserted) | — |
| `debugui::DebugUi` and its windows | Main thread | — |
| `engine::App` | Created, run and destroyed on the main thread | — |

A job must not call a main-thread service. If it needs one, it records what to do in its own slice and the system acts on it after `wait()`, on the main thread.

## Future

Vulkan allows recording command buffers on several threads; the job system is what will drive that. `std::jthread`, `std::mutex` and `std::condition_variable` behave the same on Windows and Linux. Per-worker queues with work stealing are the next step if a benchmark shows the shared queue contending (see ADR-0029's *Revisit if*).
