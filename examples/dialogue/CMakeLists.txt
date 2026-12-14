add_executable(teserra_dialogue main.cpp)
target_link_libraries(teserra_dialogue PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_dialogue)
# An example of the public API only.
teserra_check_public_includes(teserra_dialogue)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 150 frames, also with the debug UI open. The
# conversation plays by itself and leaves no save behind.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(dialogue TARGET teserra_dialogue FRAMES 150 ARGS --autoplay)
endif()
