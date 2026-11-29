add_executable(teserra_text main.cpp)
target_link_libraries(teserra_text PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_text)
# An example of the public API only.
teserra_check_public_includes(teserra_text)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 120 frames, also with the debug UI open.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(text TARGET teserra_text FRAMES 120)
endif()
