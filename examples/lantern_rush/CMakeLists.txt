add_executable(teserra_lantern_rush main.cpp allies.cpp arena.cpp arena.hpp art.cpp art.hpp balance.hpp chief.cpp chief.hpp combat.hpp dash.hpp deals.cpp deals.hpp entrance.hpp events.cpp gameplay.cpp gameplay.hpp gold.cpp gold.hpp guard.hpp hitstop.hpp hud.cpp hud.hpp items.hpp lens.hpp mapview.cpp mapview.hpp loot.cpp offer.hpp omens.cpp omens.hpp post.cpp post.hpp progress.cpp progress.hpp relics.cpp relics.hpp evolve.hpp orbit.cpp orbit.hpp spit.cpp spit.hpp split.hpp swarm.cpp swarm.hpp elite.hpp powers.cpp reveal.hpp runes.cpp runes.hpp sound.hpp status.hpp streak.hpp view.hpp wall.hpp tension.cpp tension.hpp trials.cpp trials.hpp walls.cpp weather.cpp weather.hpp)
target_link_libraries(teserra_lantern_rush PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_lantern_rush)
# The showcase game is dogfooding: it may use only the public API.
teserra_check_public_includes(teserra_lantern_rush)
# assets/ next to the executable, where the App finds it as assets://.
teserra_copy_assets(teserra_lantern_rush)
# The game's font, compiled to assets/fonts/ZeroCool.tfont there. The directory is given: the function's
# default ($<TARGET_FILE_DIR>) does not generate.
teserra_add_fonts(teserra_lantern_rush SOURCES assets/fonts/ZeroCool.ttf
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/assets/fonts)
# The shaders of the game's own materials, into assets/shaders/ there.
teserra_add_shaders(teserra_lantern_rush OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/assets
    SOURCES shaders/card_flame.vert shaders/card_flame.frag shaders/fog.vert shaders/fog.frag shaders/sway.frag
            shaders/glint.frag shaders/clouds.frag shaders/crumble.frag shaders/shine.frag)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs), also with the debug UI open: 1,200 frames of
# the autoplay demo, in which the bearer wanders with every weapon and picks its level-up upgrades.
if(TESERRA_BUILD_TESTS)
    # The level-up draw (tier weights and fallbacks), the numbers, the statuses' rules and the dash, on their own.
    teserra_add_test(lantern_rush SOURCES offer_test.cpp balance_test.cpp status_test.cpp items_test.cpp dash_test.cpp weather_test.cpp gold_test.cpp view_test.cpp sound_test.cpp reveal_test.cpp reveal.hpp chief_test.cpp chief.hpp runes_test.cpp runes.hpp streak_test.cpp streak.hpp relics_test.cpp relics.hpp progress_test.cpp progress.cpp progress.hpp spit_test.cpp spit.hpp split_test.cpp split.hpp evolve_test.cpp evolve.hpp orbit_test.cpp orbit.hpp swarm_test.cpp swarm.hpp elite_test.cpp elite.hpp omens_test.cpp omens.hpp wall_test.cpp wall.hpp mapview_test.cpp mapview.hpp post_test.cpp post.hpp lens_test.cpp lens.hpp trials_test.cpp trials.hpp tension_test.cpp tension.hpp entrance_test.cpp entrance.hpp guard_test.cpp guard.hpp hitstop_test.cpp hitstop.hpp gold.hpp view.hpp sound.hpp offer.hpp balance.hpp status.hpp items.hpp dash.hpp weather.hpp DEPENDS core scene assets platform)
    teserra_add_smoke_run(lantern_rush TARGET teserra_lantern_rush FRAMES 1200 ARGS --autoplay)

    # The demo with slow frames (#939): slow_frames.trpl is a replay of 200 frames of 220 ms without input, long
    # enough for things to end in one frame that otherwise end apart, whatever the speed of the machine.
    add_test(NAME examples.lantern_rush.slow_frames
             COMMAND teserra_lantern_rush --hidden-window --no-audio --autoplay
                     --replay ${CMAKE_CURRENT_SOURCE_DIR}/slow_frames.trpl
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(examples.lantern_rush.slow_frames PROPERTIES
        FAIL_REGULAR_EXPRESSION "[[](error|critical)]"
        SKIP_REGULAR_EXPRESSION "${TESERRA_SMOKE_SKIP_REGEX}"
        RESOURCE_LOCK examples.lantern_rush.log # every run of the game writes the same log file
        LABELS "examples")
endif()
