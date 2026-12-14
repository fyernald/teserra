add_executable(teserra_input_actions main.cpp)
target_link_libraries(teserra_input_actions PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_input_actions)
# An example of the public API only.
teserra_check_public_includes(teserra_input_actions)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 150 frames, also with the debug UI open. The
# demo hits, rebinds and resets by itself, and leaves no bindings file behind.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(input_actions TARGET teserra_input_actions FRAMES 150 ARGS --autoplay)
endif()
