# ADR-0030: An engine profiler behind the existing profile macros, next to Tracy

- **Status:** Accepted
- **Date:** 2026-11-29
- **Related:** #368 (epic), #369 (CPU profiler), #370 (Profiler window), #371 (GPU timings), [ADR-0023 Tracy](0023-profiling-tracy.md), [ADR-0029 job system](0029-job-system.md), [threading.md](../architecture/threading.md)

## Context

ADR-0023 put Tracy behind `TESERRA_PROFILE_*` macros. Tracy is excellent for deep sessions, but it needs a profile build, a separate viewer of the right version and a connection, so nobody looks at a frame's cost while simply running the game. Now that work runs on several threads (ADR-0029) and before the 3D renderer and Vulkan, we want to see in the running game, every frame, where the time goes: per phase, system and pass, per thread, and on the GPU (#371).

## Decision

We will keep the macros as the only instrumentation and give them a second consumer, `teserra::Profiler` in `teserra_core`, read by a Dear ImGui window in the debug UI (#370):

- **Same macros, two backends.** `TESERRA_PROFILE_SCOPE`, `_SCOPE_DYNAMIC`, `_FUNCTION` and `_THREAD_NAME` record into the engine profiler when `TESERRA_WITH_PROFILER` is on (default ON, a PUBLIC definition of `teserra_core`), and into Tracy when `TESERRA_ENABLE_PROFILING` is on, independently. With both off they expand to nothing, as before.
- **One process-wide profiler** (`Profiler::instance()`), because zones come from any code on any thread; the App ends its frames (`endFrame()` at the frame boundary).
- **Per-thread buffers, each guarded by its own `std::mutex`,** taken with `std::lock_guard` when a zone ends and when `endFrame()` collects it, so the lock is almost never contended; the thread list and the name table have a `std::mutex` each.
- **Never allocate while recording.** `configure()` allocates everything: a ring of 262 144 zones (6 MiB) in which each frame's zones are contiguous, 300 frame records, and each thread's buffer (8 192 zones) when it first records. When busy frames fill the ring, the oldest frames leave the history; a thread that records more than its buffer holds in one frame drops the rest and counts them. Names are interned into a fixed table (4 096 names, 128 KiB of text, an open-addressing index): a string literal once per call site (a function-local `static` in the macro), a dynamic name (a system's) by content.
- **Zones are recorded when they end** (start and end known), with their depth on their thread; a frame holds the zones that ended in it.
- **Switches:** recording on/off (off costs one atomic load per zone), and pause, which keeps the history still for reading.

## Measurements

`teserra_core_bench "[profiler]"`, Release, i7-14700KF: 2 000 zones (1 000 nested pairs) take 85.6 µs recorded and collected by `endFrame()`, **43 ns per zone**; with recording off 3.3 µs, 1.6 ns per zone. A frame of the demo game records a few hundred zones: about 10 µs.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| Only Tracy | Needs a profile build, a viewer and a connection; not visible in an ordinary run, and not in testers' builds. |
| Tracy's client API as the data source for an in-game view | Tracy's in-process data is not an API meant for that, and it's compiled out of normal builds. |
| Lock-free per-thread ring buffers | Removes an uncontended lock (~20 ns); the measured total is 43 ns per zone, acceptable, and the mutex version is obviously correct. Revisit if zone counts grow by an order of magnitude. |
| Growing `std::vector`s per frame | Simpler, but every frame slot, every new name and every new thread allocated during play, which the steady-state allocation tests (correctly) caught. |
| Begin/end events instead of finished zones | Lets the viewer show zones still open at a frame's end, at twice the records; the frame boundary rarely cuts through a zone that matters. |

## Consequences

**Positive**
- Every existing `TESERRA_PROFILE_*` site shows up in the game without a profile build; Tracy keeps working unchanged.
- Fixed memory (about 6.5 MiB plus 192 KiB per thread) and no allocation while recording.

**Negative / costs**
- ~43 ns per zone in every build where it's compiled in; zones in very hot loops (per entity) would be too expensive — they shouldn't be there anyway.
- One global instance: tests that use it share it (they `configure()` it first).

**Follow-up work**
- #370: the Profiler window. #371: GPU timings of debug groups (timestamp queries in the RHI), added to frames as GPU zones: since every pass already opens a debug group, the RHI times debug groups rather than asking the renderer to place timestamps ([rhi.md: GPU timings](../architecture/rhi.md#gpu-timings)).

## Revisit if

- A frame records tens of thousands of zones (the ring then holds few frames, or the lock shows up in profiles).
- Names exceed the fixed table (zones would show without a name).
