add_executable(teserra_particles main.cpp)
target_link_libraries(teserra_particles PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_particles)
# An example of the public API only.
teserra_check_public_includes(teserra_particles)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 120 frames, also with the debug UI open.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(particles TARGET teserra_particles FRAMES 120)
endif()
