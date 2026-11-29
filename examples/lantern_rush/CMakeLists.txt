add_executable(teserra_lantern_rush main.cpp art.cpp art.hpp gameplay.cpp gameplay.hpp)
target_link_libraries(teserra_lantern_rush PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_lantern_rush)
# The showcase game is dogfooding: it may use only the public API.
teserra_check_public_includes(teserra_lantern_rush)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 600 frames, also with the debug UI open, and a
# short stress run.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(lantern_rush TARGET teserra_lantern_rush FRAMES 600)
endif()
