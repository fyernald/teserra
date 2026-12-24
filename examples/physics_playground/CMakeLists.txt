add_executable(teserra_physics_playground main.cpp)
target_link_libraries(teserra_physics_playground PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_physics_playground)
# An example of the public API only.
teserra_check_public_includes(teserra_physics_playground)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 600 frames, also with the debug UI open. The
# car drives by itself and a crate is dragged and dropped.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(physics_playground TARGET teserra_physics_playground FRAMES 600 ARGS --autoplay --frame-time 16)
endif()
