# teserra_player: runs a game made in the editor (ADR-0054), from its project file. An export ships it, renamed
# after the game, with the project file and the assets packed beside it. It holds no editor code.

add_executable(teserra_player main.cpp)
target_compile_features(teserra_player PRIVATE cxx_std_20)
teserra_set_warnings(teserra_player)
target_link_libraries(teserra_player PRIVATE teserra_engine)

# Smoke run (docs/guides/testing-strategy.md#example-smoke-runs): a small project with a first scene.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(player TARGET teserra_player FRAMES 120
        ARGS "${CMAKE_CURRENT_SOURCE_DIR}/smoke/smoke.tproject")
endif()
