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
#define TESERRA_DETAIL_VSYNC_WAIT_NAME "Vsync wait"

#define TESERRA_PROFILE_CONCAT_INNER(a, b) a##b
#define TESERRA_PROFILE_CONCAT(a, b) TESERRA_PROFILE_CONCAT_INNER(a, b)

// The engine profiler's part (TESERRA_WITH_PROFILER, ON by default): a ProfileScope per zone.
#if TESERRA_WITH_PROFILER
#include <teserra/core/profiler.hpp>

#include <string_view>

#define TESERRA_DETAIL_ENGINE_SCOPE(name)                                                                    \
    static const ::teserra::u32 TESERRA_PROFILE_CONCAT(teserraEngineZoneName, __LINE__) =                    \
        ::teserra::Profiler::instance().internLiteral(name);                                                 \
    const ::teserra::ProfileScope TESERRA_PROFILE_CONCAT(teserraEngineZone, __LINE__) {                      \
        TESERRA_PROFILE_CONCAT(teserraEngineZoneName, __LINE__)                                              \
    }
#define TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name)                                                            \
    const ::teserra::ProfileScope TESERRA_PROFILE_CONCAT(teserraEngineZone, __LINE__) {                      \
        std::string_view(name)                                                                               \
    }
#define TESERRA_DETAIL_ENGINE_THREAD_NAME(name) ::teserra::Profiler::instance().setThreadName(name)
static_assert(::teserra::kVsyncWaitZoneName == TESERRA_DETAIL_VSYNC_WAIT_NAME);
#else
#define TESERRA_DETAIL_ENGINE_SCOPE(name) static_cast<void>(0)
#define TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name) static_cast<void>(0)
#define TESERRA_DETAIL_ENGINE_THREAD_NAME(name) static_cast<void>(0)
#endif

// Tracy's part (TESERRA_ENABLE_PROFILING, the profile presets).
#if defined(TESERRA_ENABLE_PROFILING) && TESERRA_ENABLE_PROFILING
#include <tracy/Tracy.hpp>

#include <cstring>
#include <string_view>

// ZoneNamed rather than ZoneScoped: the zone variable is named by line, so two zones fit in one scope (the
// function's and a part of it, as GlSwapchain::present() has).
#define TESERRA_DETAIL_TRACY_SCOPE(name)                                                                     \
    ZoneNamedN(TESERRA_PROFILE_CONCAT(teserraTracyZone, __LINE__), name, true)
// A transient zone: its source location carries the name, so the viewer and its exports group the zones
// of each system or pass under their own names, not under the function that ran them.
#define TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name)                                                             \
    const std::string_view TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__) = (name);                       \
    const tracy::ScopedZone TESERRA_PROFILE_CONCAT(teserraZone, __LINE__)(                                   \
        TracyLine, TracyFile, std::strlen(TracyFile), TracyFunction, std::strlen(TracyFunction),             \
        TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__).data(),                                            \
        TESERRA_PROFILE_CONCAT(teserraZoneName, __LINE__).size(), -1, true)
#define TESERRA_DETAIL_TRACY_FUNCTION()                                                                      \
    ZoneNamed(TESERRA_PROFILE_CONCAT(teserraTracyFunction, __LINE__), true)
#define TESERRA_PROFILE_FRAME_MARK() FrameMark
#define TESERRA_PROFILE_ALLOC(ptr, size) TracyAlloc(ptr, size)
#define TESERRA_PROFILE_FREE(ptr) TracyFree(ptr)
#define TESERRA_DETAIL_TRACY_THREAD_NAME(name) tracy::SetThreadName(name)
#else
#define TESERRA_DETAIL_TRACY_SCOPE(name) static_cast<void>(0)
#define TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name) static_cast<void>(0)
#define TESERRA_DETAIL_TRACY_FUNCTION() static_cast<void>(0)
#define TESERRA_PROFILE_FRAME_MARK() static_cast<void>(0)
#define TESERRA_PROFILE_ALLOC(ptr, size) static_cast<void>(0)
#define TESERRA_PROFILE_FREE(ptr) static_cast<void>(0)
#define TESERRA_DETAIL_TRACY_THREAD_NAME(name) static_cast<void>(0)
#endif

#define TESERRA_PROFILE_SCOPE(name)                                                                          \
    TESERRA_DETAIL_ENGINE_SCOPE(name);                                                                       \
    TESERRA_DETAIL_TRACY_SCOPE(name)
#define TESERRA_PROFILE_SCOPE_DYNAMIC(name)                                                                  \
    TESERRA_DETAIL_ENGINE_SCOPE_DYNAMIC(name);                                                               \
    TESERRA_DETAIL_TRACY_SCOPE_DYNAMIC(name)
#define TESERRA_PROFILE_FUNCTION()                                                                           \
    TESERRA_DETAIL_ENGINE_SCOPE(static_cast<const char*>(__func__));                                         \
    TESERRA_DETAIL_TRACY_FUNCTION()
#define TESERRA_PROFILE_THREAD_NAME(name)                                                                    \
    TESERRA_DETAIL_ENGINE_THREAD_NAME(name);                                                                 \
    TESERRA_DETAIL_TRACY_THREAD_NAME(name)
#define TESERRA_PROFILE_VSYNC_WAIT() TESERRA_PROFILE_SCOPE(TESERRA_DETAIL_VSYNC_WAIT_NAME)
