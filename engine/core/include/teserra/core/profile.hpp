#pragma once

// Profiling instrumentation (ADR-0023, ADR-0030). Engine code marks scopes, frames, allocations and threads
// with these macros as it is written. With TESERRA_WITH_PROFILER (ON by default) scopes and thread names feed
// the engine's own profiler (<teserra/core/profiler.hpp>), which the debug UI's Profiler window shows. With
// TESERRA_ENABLE_PROFILING (the profile presets) they are also Tracy's. With both off they expand to nothing:
// arguments are not evaluated, no code is generated, and Tracy is not linked.
//
//   void Renderer::render() {
//       TESERRA_PROFILE_FUNCTION();
//       { TESERRA_PROFILE_SCOPE("Sort sprites"); ... }
//   }
//
//   TESERRA_PROFILE_SCOPE(name)          zone named by a string literal until the end of the enclosing scope
//   TESERRA_PROFILE_SCOPE_DYNAMIC(name)  zone named by a std::string_view known at run time (a system, a
//   pass) TESERRA_PROFILE_FUNCTION()           zone named after the enclosing function
//   TESERRA_PROFILE_FRAME_MARK()         end of a frame for Tracy, once per main loop iteration (the engine
//                                        profiler's frames end with Profiler::endFrame(), which the App
//                                        calls)
//   TESERRA_PROFILE_ALLOC(ptr, size)     memory allocation of `size` bytes at `ptr`
//   TESERRA_PROFILE_FREE(ptr)            release of the allocation at `ptr`
//   TESERRA_PROFILE_THREAD_NAME(name)    name of the calling thread in the profiler (a string literal)
//   TESERRA_PROFILE_VSYNC_WAIT()         zone around the call that waits for the display with vsync on
//                                        (kVsyncWaitZoneName), so that the Profiler window can tell waiting
//                                        from work (#425); RHI backends record it, only while vsync is on
//
// A scope macro declares variables, so it is a statement of its own; TESERRA_PROFILE_SCOPE and
// TESERRA_PROFILE_FUNCTION at most once per block.

#if !defined(TESERRA_WITH_PROFILER)
#define TESERRA_WITH_PROFILER 0
#endif

// kVsyncWaitZoneName as a literal, which Tracy's zones need.
/// The name of the zone TESERRA_PROFILE_VSYNC_WAIT() opens.
#define TESERRA_DETAIL_VSYNC_WAIT_NAME "Vsync wait"

/// Implementation detail of TESERRA_PROFILE_CONCAT.
#define TESERRA_PROFILE_CONCAT_INNER(a, b) a##b
/// Joins `a` and `b` into one name, after expanding them, for the names of the variables of a scope.
#define TESERRA_PROFILE_CONCAT(a, b) TESERRA_PROFILE_CONCAT_INNER(a, b)

// The engine profiler's part (TESERRA_WITH_PROFILER, ON by default): a ProfileScope per zone.
#if TESERRA_WITH_PROFILER
#include <teserra/core/profiler.hpp>

#include <string_view>

/// Implementation detail of TESERRA_PROFILE_SCOPE: the zone of the engine's own profiler.
#define TESERRA_DETAIL_ENGINE_SCOPE(name)                                                                    \
    static const ::teserra::u32 TESERRA_PROFILE_CONCAT(teserraEngineZoneName, __LINE__) =                    \
        ::teserra::Profiler::instance().internLiteral(name);                                                 \
    const ::teserra::ProfileScope TESERRA_PROFILE_CONCAT(teserraEngineZone, __LINE__) {                      \
        TESERRA_PROFILE_CONCAT(teserraEngineZoneName, __LINE__)                                              \
    }
/// Implementation detail of TESERRA_PROFILE_SCOPE_DYNAMIC: the zone of the engine's own profiler.
#define TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name)                                                            \
    const ::teserra::ProfileScope TESERRA_PROFILE_CONCAT(teserraEngineZone, __LINE__) {                      \
        std::string_view(name)                                                                               \
    }
/// Implementation detail of TESERRA_PROFILE_THREAD_NAME: the name in the engine's own profiler.
#define TESERRA_DETAIL_ENGINE_THREAD_NAME(name) ::teserra::Profiler::instance().setThreadName(name)
static_assert(::teserra::kVsyncWaitZoneName == TESERRA_DETAIL_VSYNC_WAIT_NAME);
#else
/// Implementation detail of TESERRA_PROFILE_SCOPE: nothing without the engine's profiler.
#define TESERRA_DETAIL_ENGINE_SCOPE(name) static_cast<void>(0)
/// Implementation detail of TESERRA_PROFILE_SCOPE_DYNAMIC: nothing without the engine's profiler.
#define TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name) static_cast<void>(0)
/// Implementation detail of TESERRA_PROFILE_THREAD_NAME: nothing without the engine's profiler.
#define TESERRA_DETAIL_ENGINE_THREAD_NAME(name) static_cast<void>(0)
#endif

// Tracy's part (TESERRA_ENABLE_PROFILING, the profile presets).
#if defined(TESERRA_ENABLE_PROFILING) && TESERRA_ENABLE_PROFILING
#include <tracy/Tracy.hpp>

#include <cstring>
#include <string_view>

// ZoneNamed rather than ZoneScoped: the zone variable is named by line, so two zones fit in one scope (the
// function's and a part of it, as GlSwapchain::present() has).
/// Implementation detail of TESERRA_PROFILE_SCOPE: the zone of Tracy.
#define TESERRA_DETAIL_TRACY_SCOPE(name)                                                                     \
    ZoneNamedN(TESERRA_PROFILE_CONCAT(teserraTracyZone, __LINE__), name, true)
// A transient zone: its source location carries the name, so the viewer and its exports group the zones
// of each system or pass under their own names, not under the function that ran them.
/// Implementation detail of TESERRA_PROFILE_SCOPE_DYNAMIC: the zone of Tracy.
#define TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name)                                                             \
    const std::string_view TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__) = (name);                       \
    const tracy::ScopedZone TESERRA_PROFILE_CONCAT(teserraZone, __LINE__)(                                   \
        TracyLine, TracyFile, std::strlen(TracyFile), TracyFunction, std::strlen(TracyFunction),             \
        TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__).data(),                                            \
        TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__).size(), -1, true)
/// Implementation detail of TESERRA_PROFILE_FUNCTION: the zone of Tracy.
#define TESERRA_DETAIL_TRACY_FUNCTION()                                                                      \
    ZoneNamed(TESERRA_PROFILE_CONCAT(teserraTracyFunction, __LINE__), true)
/// The end of a frame for Tracy, once per main loop iteration; nothing without Tracy.
#define TESERRA_PROFILE_FRAME_MARK() FrameMark
/// A memory allocation of `size` bytes at `ptr`, for Tracy; nothing without Tracy.
#define TESERRA_PROFILE_ALLOC(ptr, size) TracyAlloc(ptr, size)
/// The release of the allocation at `ptr`, for Tracy; nothing without Tracy.
#define TESERRA_PROFILE_FREE(ptr) TracyFree(ptr)
/// Implementation detail of TESERRA_PROFILE_THREAD_NAME: the name in Tracy.
#define TESERRA_DETAIL_TRACY_THREAD_NAME(name) tracy::SetThreadName(name)
#else
/// Implementation detail of TESERRA_PROFILE_SCOPE: nothing without Tracy.
#define TESERRA_DETAIL_TRACY_SCOPE(name) static_cast<void>(0)
/// Implementation detail of TESERRA_PROFILE_SCOPE_DYNAMIC: nothing without Tracy.
#define TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name) static_cast<void>(0)
/// Implementation detail of TESERRA_PROFILE_FUNCTION: nothing without Tracy.
#define TESERRA_DETAIL_TRACY_FUNCTION() static_cast<void>(0)
/// The end of a frame for Tracy, once per main loop iteration; nothing without Tracy.
#define TESERRA_PROFILE_FRAME_MARK() static_cast<void>(0)
/// A memory allocation of `size` bytes at `ptr`, for Tracy; nothing without Tracy.
#define TESERRA_PROFILE_ALLOC(ptr, size) static_cast<void>(0)
/// The release of the allocation at `ptr`, for Tracy; nothing without Tracy.
#define TESERRA_PROFILE_FREE(ptr) static_cast<void>(0)
/// Implementation detail of TESERRA_PROFILE_THREAD_NAME: nothing without Tracy.
#define TESERRA_DETAIL_TRACY_THREAD_NAME(name) static_cast<void>(0)
#endif

/// A zone named by a string literal, until the end of the enclosing scope.
#define TESERRA_PROFILE_SCOPE(name)                                                                          \
    TESERRA_DETAIL_ENGINE_SCOPE(name);                                                                       \
    TESERRA_DETAIL_TRACY_SCOPE(name)
/// A zone named by a std::string_view known at run time, until the end of the enclosing scope.
#define TESERRA_PROFILE_SCOPE_DYNAMIC(name)                                                                  \
    TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name);                                                               \
    TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name)
/// A zone named after the enclosing function, until its end.
#define TESERRA_PROFILE_FUNCTION()                                                                           \
    TESERRA_DETAIL_ENGINE_SCOPE(static_cast<const char*>(__func__));                                         \
    TESERRA_DETAIL_TRACY_FUNCTION()
/// Names the calling thread in the profiler; `name` is a string literal.
#define TESERRA_PROFILE_THREAD_NAME(name)                                                                    \
    TESERRA_DETAIL_ENGINE_THREAD_NAME(name);                                                                 \
    TESERRA_DETAIL_TRACY_THREAD_NAME(name)
/// A zone around the call that waits for the display with vsync on, so that the Profiler window can tell
/// waiting from work.
#define TESERRA_PROFILE_VSYNC_WAIT() TESERRA_PROFILE_SCOPE(TESERRA_DETAIL_VSYNC_WAIT_NAME)
