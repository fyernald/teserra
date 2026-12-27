teserra_add_module(core LAYER 0
    PUBLIC_HEADERS
        include/teserra/core/assert.hpp
        include/teserra/core/color.hpp
        include/teserra/core/config.hpp
        include/teserra/core/console.hpp
        include/teserra/core/curve.hpp
        include/teserra/core/easing.hpp
        include/teserra/core/flags.hpp
        include/teserra/core/handle.hpp
        include/teserra/core/handle_pool.hpp
        include/teserra/core/job_system.hpp
        include/teserra/core/linear_arena.hpp
        include/teserra/core/log.hpp
        include/teserra/core/log_buffer.hpp
        include/teserra/core/math.hpp
        include/teserra/core/profile.hpp
        include/teserra/core/profile_summary.hpp
        include/teserra/core/profiler.hpp
        include/teserra/core/random.hpp
        include/teserra/core/result.hpp
        include/teserra/core/types.hpp
    SOURCES
        src/assert.cpp
        src/color.cpp
        src/console.cpp
        src/easing.cpp
        src/job_system.cpp
        src/linear_arena.cpp
        src/log.cpp
        src/log_buffer.cpp
        src/profile_summary.cpp
        src/profiler.cpp
        src/random.cpp
        src/version.cpp
)

# spdlog stays behind the logging facade (ADR-0011): PRIVATE, so neither its headers nor fmt's reach
# users of teserra_core. The header check in tests/ verifies it.
find_package(spdlog CONFIG REQUIRED)
teserra_link_third_party(core PRIVATE spdlog::spdlog)

# The job system's worker threads (std::jthread) need the platform's thread library on Linux.
find_package(Threads REQUIRED)
teserra_link_third_party(core PRIVATE Threads::Threads)

# glm is PUBLIC: engine headers use its types through <teserra/core/math.hpp> (ADR-0008). Its
# configuration is fixed here, once, as PUBLIC definitions; nothing else may define GLM_* macros, because
# translation units compiled with different glm settings would violate the ODR.
find_package(glm CONFIG REQUIRED)
teserra_link_third_party(core PUBLIC glm::glm-header-only)
target_compile_definitions(teserra_core PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)

# No fused multiply-add (#983): a fused a * b + c rounds once instead of twice, so a compiler that targets a CPU
# with it (GCC 14 and later on Ubuntu 26.04 do by default) would give other last bits than the others, and
# replays would drift. PUBLIC, because the inline math of the headers and the systems of games have to round the
# same way. MSVC does not fuse by default.
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(teserra_core PUBLIC /clang:-ffp-contract=off)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(teserra_core PUBLIC -ffp-contract=off)
endif()

# tl-expected is PUBLIC: Result<T> is tl::expected in engine signatures (ADR-0016). Header-only.
find_package(tl-expected CONFIG REQUIRED)
teserra_link_third_party(core PUBLIC tl::expected)

# Tracy is PUBLIC when profiling is on: the TESERRA_PROFILE_* macros expand to Tracy's in every module and
# game (ADR-0023). Without TESERRA_ENABLE_PROFILING nothing of Tracy is found, linked or included.
if(TESERRA_ENABLE_PROFILING)
    find_package(Tracy CONFIG REQUIRED)
    teserra_link_third_party(core PUBLIC Tracy::TracyClient)
    target_compile_definitions(teserra_core PUBLIC TESERRA_ENABLE_PROFILING=1)
endif()

# TESERRA_WITH_PROFILER is PUBLIC: the TESERRA_PROFILE_* macros expand in every module and game, and must agree
# on whether they record into the engine profiler (ADR-0030).
if(TESERRA_WITH_PROFILER)
    target_compile_definitions(teserra_core PUBLIC TESERRA_WITH_PROFILER=1)
endif()

# TESERRA_ENABLE_ASSERTS is PUBLIC: TESERRA_ASSERT expands in the code of every module and game that uses
# it, so they all check (or skip) assertions the same way (ADR-0016).
if(TESERRA_ENABLE_ASSERTS STREQUAL "DEFAULT")
    set(asserts_enabled "$<IF:$<CONFIG:Debug,RelWithDebInfo>,1,0>")
elseif(TESERRA_ENABLE_ASSERTS)
    set(asserts_enabled 1)
else()
    set(asserts_enabled 0)
endif()
target_compile_definitions(teserra_core PUBLIC "TESERRA_ENABLE_ASSERTS=${asserts_enabled}")

# <teserra/core/version.hpp> is generated from the project version so it has a single source of truth.
set(generated_include_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/include")
configure_file(version.hpp.in "${generated_include_dir}/teserra/core/version.hpp" @ONLY)
target_sources(teserra_core
    PUBLIC FILE_SET HEADERS
        BASE_DIRS "${generated_include_dir}"
        FILES "${generated_include_dir}/teserra/core/version.hpp"
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
