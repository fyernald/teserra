add_executable(teserra_mixer main.cpp)
target_link_libraries(teserra_mixer PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_mixer)
# An example of the public API only.
teserra_check_public_includes(teserra_mixer)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 240 frames, also with the debug UI open. The
# demo crossfades and switches the snapshot by itself.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(mixer TARGET teserra_mixer FRAMES 240 ARGS --autoplay)
endif()
