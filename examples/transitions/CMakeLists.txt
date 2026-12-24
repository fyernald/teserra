add_executable(teserra_transitions main.cpp)
target_link_libraries(teserra_transitions PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_transitions)
# An example of the public API only.
teserra_check_public_includes(teserra_transitions)

# The planets of the loading screen: assets://planets/1.planet to 8.planet, which the App mounts at assets/ next
# to the executable.
teserra_copy_assets(teserra_transitions)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 400 frames, also with the debug UI open. The
# demo changes scenes by itself.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(transitions TARGET teserra_transitions FRAMES 400 ARGS --autoplay --frame-time 16)
endif()
