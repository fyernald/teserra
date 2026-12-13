add_executable(teserra_platformer main.cpp)
target_link_libraries(teserra_platformer PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_platformer)
teserra_check_public_includes(teserra_platformer)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 150 frames, also with the debug UI open. The
# hero runs and jumps by itself, and the camera blends to the flag's shot and back.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(platformer TARGET teserra_platformer FRAMES 150 ARGS --autoplay)
endif()
