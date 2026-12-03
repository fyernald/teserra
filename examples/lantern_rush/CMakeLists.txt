add_executable(teserra_lantern_rush main.cpp art.cpp art.hpp balance.hpp gameplay.cpp gameplay.hpp hud.cpp hud.hpp offer.hpp)
target_link_libraries(teserra_lantern_rush PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_lantern_rush)
# The showcase game is dogfooding: it may use only the public API.
teserra_check_public_includes(teserra_lantern_rush)
# assets/ next to the executable, where the App finds it as assets://.
teserra_copy_assets(teserra_lantern_rush)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs), also with the debug UI open: 1,200 frames of
# the autoplay demo, in which the bearer wanders with every weapon and picks its level-up upgrades.
if(TESERRA_BUILD_TESTS)
    # The level-up draw on its own: tier weights and fallbacks.
    teserra_add_test(lantern_rush SOURCES offer_test.cpp offer.hpp balance.hpp DEPENDS core)
    teserra_add_smoke_run(lantern_rush TARGET teserra_lantern_rush FRAMES 1200 ARGS --autoplay)
endif()
