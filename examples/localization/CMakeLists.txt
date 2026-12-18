add_executable(teserra_localization main.cpp)
target_link_libraries(teserra_localization PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_localization)
# An example of the public API only.
teserra_check_public_includes(teserra_localization)
# assets/lang/ next to the executable, where the App finds it as assets://lang/.
teserra_copy_assets(teserra_localization)
# The build fails if French or German lacks a line of English. German lacks the tip on purpose, to show the
# fallback at run time.
teserra_check_localization(teserra_localization REFERENCE en ALLOW_MISSING de:tip)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 150 frames, also with the debug UI open. The
# demo switches through its three languages by itself.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(localization TARGET teserra_localization FRAMES 150 ARGS --autoplay)
endif()
