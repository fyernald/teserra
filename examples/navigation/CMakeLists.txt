add_executable(teserra_navigation main.cpp)
target_link_libraries(teserra_navigation PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_navigation)
teserra_check_public_includes(teserra_navigation)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 120 frames, also with the debug UI open.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(navigation TARGET teserra_navigation FRAMES 120)
endif()
