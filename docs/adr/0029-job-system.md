# ADR-0029: A job system with one mutex-guarded queue and bounded spinning

- **Status:** Accepted
- **Date:** 2026-11-29
- **Related:** #351 (epic), #352 (spike), #353 (job system), [threading.md](../architecture/threading.md), [ADR-0023 profiling](0023-profiling-tracy.md)

## Context

Teserra ran every frame on one thread. The frame's CPU work (ECS systems, render extraction, sprite batching, tilemap chunk meshing, asset decoding) is mostly per-entity loops over data that each item owns, which spread over cores without sharing state. The epic (#351) asks for a job system the engine and games use, with shared state always guarded by a `std::mutex` taken through `std::lock_guard`, and for numbers that show the gain. The spike (#352) was to choose the shape with numbers: one shared queue or per-worker queues with stealing, and what a job costs.

Constraints: the OpenGL context, the window and input stay on the main thread; a steady-state frame allocates nothing; correctness must never depend on timing; the same code must build with MSVC, GCC and Clang on Windows and Linux.

## Decision

We will have one `teserra::JobSystem` in `teserra_core`, owned by the App (`App::jobs()`, `AppConfig::workerThreads`, `--workers N`):

- **Workers:** a fixed pool of `std::jthread`s, hardware threads - 1 by default. `0` runs every job inline on the submitting thread, which is the single-threaded engine.
- **One queue:** a ring buffer of jobs allocated once, guarded by one `std::mutex`. Every access takes it with `std::lock_guard`; `std::unique_lock` is used only where a `std::condition_variable` waits on it. A full ring runs the job inline.
- **Jobs in place:** a job is a trivially copyable callable of at most 48 bytes (`kMaxJobSize`), copied into the ring, so submitting allocates nothing. Larger state is captured by pointer or reference; `submit()` rejects other callables at compile time.
- **API:** `submit(WaitGroup&, job)`, `wait(WaitGroup&)` and `parallelFor(begin, end, grain, body(first, last))`. Slices start at `begin + k * grain`, so each call writes its own output slot and results are identical for any worker count.
- **Waiting helps:** `wait()` runs queued jobs until its group is done, so the main thread works instead of blocking and nested waits from jobs cannot deadlock.
- **Bounded spinning:** an idle thread checks the queue (an atomic mirror of its size) for up to 50 µs, yielding, before it sleeps on the condition variable; producers notify only when a thread sleeps. Workers that just finished a job pick up the next one without the wake-up latency, and idle workers between frames still sleep.
- **Statistics:** per-worker job counts and busy time, inline and helped jobs, queue high-water mark: what the debug UI's Jobs window shows.

## Measurements

`teserra_core_bench "[jobs]"` (`benchmarks/core/job_system_bench.cpp`), Release (`windows-msvc-bench`), 50 samples, mean; Intel Core i7-14700KF (8 P-cores + 12 E-cores, 28 threads), 32 GB, RTX 4090, Windows 11. `parallelFor` items cost about 140 ns each (a few dozen floating-point operations, about what transforming and culling a sprite costs), grain 1 024. Each sample is one call, so it includes waking the workers, as the first `parallelFor` of a frame does.

| Workers | 1 000 empty jobs | 10 000 items | 100 000 items | 1 000 000 items |
|---|---|---|---|---|
| 0 (serial) | 35 µs | 1.48 ms | 15.0 ms | 138 ms |
| 1 | 130 µs | 0.82 ms (1.8×) | 7.51 ms (2.0×) | 72.5 ms (1.9×) |
| 2 | 231 µs | 0.72 ms (2.1×) | 5.23 ms (2.9×) | 48.1 ms (2.9×) |
| 4 | 292 µs | 0.80 ms (1.8×) | 3.19 ms (4.7×) | 28.8 ms (4.8×) |
| 8 | 183 µs | 0.86 ms (1.7×) | 2.28 ms (6.6×) | 16.2 ms (8.5×) |
| 27 (default) | 161 µs | 0.67 ms (2.2×) | 1.85 ms (8.1×) | 12.2 ms (11.3×) |

- **A job costs 0.15–0.3 µs** with spinning workers. Before bounded spinning (every push notified, every idle thread slept at once), 1 000 empty jobs took 1.26 ms with 8 workers and 1.41 ms with 27, and 100 000 items with 27 workers 2.48 ms: the wake-ups, not the mutex, were the cost.
- **Scaling** is near-linear up to the 8 P-cores (with the calling thread, 1 worker is 2 threads) and continues more slowly on the E-cores and hyperthreads.
- **Small ranges** (10 slices of ~150 µs) gain about 2×: the wake-up of sleeping workers is a fixed cost of ~0.3–0.5 ms per frame's first `parallelFor`. Ranges under ~1 ms of work should stay serial or use a smaller grain.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| Per-worker queues with work stealing | Less contention at many thousands of tiny jobs per frame. The shared queue costs ~0.2 µs per job, and the engine's jobs are slices of 256–4 096 items (tens of microseconds or more), so the mutex is never the bottleneck at these sizes. Revisit with numbers. |
| Lock-free queue | Hard to get right, and the epic's non-goal unless a benchmark asks for one; the measured cost is the wake-up, which a lock-free queue does not remove. |
| `std::function` jobs | Allocates for captures over the small-buffer size and is not trivially copyable; the steady-state frame must allocate nothing. |
| `std::async` / `std::execution::par` | No control over thread count, affinity or waiting-helps; parallel algorithms are not available on every supported standard library. |
| A third-party library (enkiTS, Taskflow, oneTBB) | A dependency for ~300 lines; the threading rules (main-thread services, deterministic slices) are the engine's own anyway. |

## Consequences

**Positive**
- Per-entity loops get most of the machine's cores with deterministic output; `0` workers reproduces the single-threaded engine for debugging.
- No allocation per job, no locks in per-item work.
- The job system is what a Vulkan backend will record command buffers with.

**Negative / costs**
- Jobs are limited to small trivially copyable callables; capturing owning objects is a compile error, which is intentional but occasionally clumsy.
- Spinning burns up to 50 µs of CPU per idle worker after its last job of a burst.
- Hybrid CPUs scale unevenly (E-cores are slower); slices of equal size finish at different times.

**Follow-up work**
- #354: thread-safety audit of shared services, main-thread assertions, and the debug UI's Jobs window.
- #355: run non-conflicting systems of a phase in parallel.
- #356: parallel render extraction and sprite batching.
- #357: a benchmark scene and tables for every machine.

## Revisit if

- Profiles show threads waiting on the queue mutex (thousands of jobs per frame), or `stats().ranInline` grows because the ring is full: try per-worker queues with stealing.
- Idle CPU use between frames matters (laptops on battery): make the spin time configurable or zero.
- The job size limit forces awkward code in several places: consider a larger inline buffer.
