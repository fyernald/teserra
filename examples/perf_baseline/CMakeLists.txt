add_executable(teserra_perf_baseline main.cpp)
target_link_libraries(teserra_perf_baseline PRIVATE Teserra::Engine Teserra::Renderer)
teserra_set_warnings(teserra_perf_baseline)
teserra_check_public_includes(teserra_perf_baseline)

# Smoke run (docs/guides/testing-strategy.md#example-smoke-runs): a few frames of the combined scene, which
# builds every other scene too, and checks that the PERF line is written.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(perf_baseline TARGET teserra_perf_baseline FRAMES 30 ARGS --scene combined --count 500)
endif()
