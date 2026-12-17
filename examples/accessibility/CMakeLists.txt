add_executable(teserra_accessibility main.cpp)
target_link_libraries(teserra_accessibility PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_accessibility)
# An example of the public API only.
teserra_check_public_includes(teserra_accessibility)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 150 frames, also with the debug UI open. The
# demo moves the options by itself, fails the run when a setting does not follow, and saves nothing.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(accessibility TARGET teserra_accessibility FRAMES 150 ARGS --autoplay)
endif()
