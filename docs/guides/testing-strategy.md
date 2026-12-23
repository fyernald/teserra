# Testing strategy

Tests are how a solo developer keeps moving fast without breaking things. Every layer has a test style that matches it. Framework: Catch2 v3 ([ADR-0012](../adr/0012-testing-framework-catch2.md)).

## Test pyramid

```mermaid
flowchart TB
    E["Example smoke runs<br/>(run each example N frames)"]
    S["Snapshot tests<br/>(render → readback → compare to golden image)"]
    G["GPU integration tests<br/>(real backend, offscreen)"]
    R["RHI/renderer tests on the null backend<br/>(recorded command inspection)"]
    U["Unit tests<br/>(core, platform logic, ecs, assets, scene)"]
    E --- S --- G --- R --- U
```

Most tests are at the bottom: fast, deterministic, no GPU, run on every build. The upper levels catch integration and visual regressions.

## Unit tests

- Location: `engine/<module>/tests/`, one executable per module (`teserra_<module>_tests`), registered with `catch_discover_tests`.
- Naming: `TEST_CASE("HandlePool: stale handle is rejected", "[core][handle]")`.
- Must run in milliseconds, without files outside the test's own data, without a window or GPU, and without sleeping. Time is injected via a manual `Clock`.
- Assertions: every test executable installs a throwing handler with `setAssertHandler`, so a triggered `TESERRA_ASSERT` fails the current test with its message instead of aborting the run. Expected failures are tested with `REQUIRE_ASSERTS(expr)`, or `teserra::test::requireAssert([&] { ... })` to inspect the failure (kind, expression, message, location); see `<teserra/test/assert.hpp>`. Tests that need a failing assertion are wrapped in `#if TESERRA_ENABLE_ASSERTS`.
- Failures of the C runtime on Windows (a debug `assert()` in a library, such as `tl::expected::error()` on a value, or an iterator check) are printed on stderr and abort the test executable, which CTest reports as failed. Without that, the Debug CRT would open a message box and an unattended run would wait for its timeout.
- **Randomized model tests** for data structures: the ECS and `HandlePool` are tested by applying random operation sequences to both the real implementation and a naive reference (e.g. `std::map`) and comparing state after every step. Seeds are printed on failure.

### Adding a test executable

`cmake/TeserraTesting.cmake` provides one helper, used from `engine/<module>/tests/CMakeLists.txt`:

```cmake
teserra_add_test(core
    SOURCES config_test.cpp version_test.cpp
    DEPENDS core
)
```

It creates `teserra_core_tests` linked to `Catch2::Catch2WithMain` and to `teserra_test_support` (`tests/support/`: the `<teserra/test/...>` helpers, a listener that turns off console logging, installs the throwing assert handler and sends the C runtime's failure reports to stderr, and allocation-counting `operator new` / `delete` for `AllocationCounter`), applies the warning set, and registers every `TEST_CASE` as its own CTest test labeled with the module name (discovery runs when CTest starts, not at build time). Useful commands:

```bash
ctest --preset windows-msvc-debug -N          # list test cases
ctest --preset windows-msvc-debug -L core     # one module
ctest --preset windows-msvc-debug -R "version:"  # by name
```

More helpers cover guarantees that are about compilation or about ending the process:

```cmake
# Builds every public header of the module in a translation unit of its own (target
# teserra_core_header_check, part of the normal build). Fails if a header is not self-contained or
# exposes a private dependency: spdlog/fmt (ADR-0011), GLFW (ADR-0006) or <windows.h> (ADR-0015).
teserra_add_header_check(core)

# CTest test that builds the file (excluded from the normal build) and passes only if the compiler
# output matches the regex, e.g. a mismatched log format string. Labeled compile_fail and <module>.
teserra_add_compile_fail_test(core.log.format_string_is_checked
    SOURCE compile_fail/log_format_mismatch.cpp
    EXPECT "basic_format_string"
    DEPENDS core
)

# WARNINGS_AS_ERRORS makes a warning (e.g. a discarded [[nodiscard]] Result) fail the build every time.
teserra_add_compile_fail_test(core.result.discarding_is_diagnosed
    SOURCE compile_fail/result_discarded.cpp
    EXPECT "nodiscard"
    WARNINGS_AS_ERRORS
    DEPENDS core
)

# CTest test that runs a small program (no Catch2) and passes only if it ends abnormally with output
# matching the regex, e.g. TESERRA_FATAL with the default handler. Labeled abort and <module>.
teserra_add_abort_test(core.assert.fatal_aborts
    SOURCE fatal_abort.cpp
    EXPECT "Fatal error [(][^)]*fatal_abort[.]cpp:[0-9]+[)]: GPU device lost: driver reset"
    DEPENDS core
)
```

Logging is observed through `teserra::log::CallbackSink` (`teserra::test::LogCapture` in `<teserra/test/log_capture.hpp>`), never by parsing console output.

The `ci-windows` test preset also writes a JUnit report to `build/ci-windows/junit.xml`, which CI turns into annotations. Build-system tests (CTest label `cmake`) live in `tests/cmake/` and configure small fixture projects, for example to check the layer rule.

## RHI and renderer tests

- **Null backend** (`teserra_rhi_null`, `rhi::null::createHeadlessDevice()`): renderer tests build a `FramePacket` by hand, render one frame, and assert on the recorded stream (`NullDevice::submitted()`, `describeCommands()`: "2 batches, 1 pipeline switch, bind group 2 changes once"). Engine tests run an `App` with `AppConfig::backend = rhi::Backend::Null` on the headless platform and inspect the frames it rendered (`engine/engine/tests/app_render_test.cpp`). RHI validation tests assert that invalid usage is detected (draw outside a render pass, mismatched pipeline/target formats, stale handles).
- **Command stream tests**: record → serialize → compare to expected sequence.
- **Allocation tests**: a steady-state frame performs zero heap allocations ([memory and performance](../architecture/memory-and-performance.md#verifying-the-allocation-rule)).

## GPU integration tests

- Location: `tests/gpu/`. Use the real OpenGL backend with a hidden window (or the headless mechanism chosen by the spike), render offscreen, read back.
- Locally they run with the normal test command if a GPU is available; they skip (not fail) with a clear message when no suitable context can be created, unless `TESERRA_REQUIRE_GPU_TESTS=1` is set. Then they fail. Use `TESERRA_SKIP_WITHOUT_GPU(message)` from `<teserra/test/gpu.hpp>` for that skip, never a plain `SKIP`.
- **Backend:** GPU tests that can run on any backend (the App-level ones in `engine/engine/tests/`) take it from `TESERRA_GPU_BACKEND` (`test::gpuTestBackend()`, `opengl` by default), so a Vulkan backend joins by running the same tests with `vulkan`.
- **Headless GPU testing in CI** (#110, spike #52): the `windows-msvc` job's step "GPU tests on llvmpipe" runs the tests (the job has no run without it since #874). It puts Mesa's llvmpipe, a software OpenGL 4.6 driver, next to every test executable and example as `opengl32.dll` + `libgallium_wgl.dll` (Mesa 26.3.0 from `pal1000/mesa-dist-win`, pinned, SHA-256 checked, cached). It then runs the whole suite with `TESERRA_REQUIRE_GPU_TESTS=1` and `GALLIUM_DRIVER=llvmpipe`, and fails if any test or example did not run. llvmpipe renders deterministically, so exact readbacks hold. Rendering PRs still get a local hardware run before merging (PR checklist item), because llvmpipe is not a real driver.
- Key GPU tests: orientation and winding tests ([ADR-0024](../adr/0024-coordinate-conventions.md)), clear/triangle/textured quad, bind group remapping, frames-in-flight ring buffer correctness, swapchain resize.
- **Convention tests** (`[conventions]` in `engine/rhi/backends/opengl/tests/opengl_gpu_test.cpp`) use RHI calls only, so the Vulkan backend will run them unchanged as conformance tests. They read texels back with `copyTextureToBuffer` into a `Readback` buffer, then `waitIdle()` and `map()`:
  - a green counter-clockwise triangle in the top-left corner and a red clockwise one in the top-right corner, with back faces culled, are rendered to a texture: the green one must be in row 0 and the red one absent;
  - the next pass samples that texture into another one, with no barrier call, and the readback must match;
  - the same scene in the swapchain image is read back before `present()`.
- **The window itself is checked by eye.** Drivers leave the pixels of a hidden window undefined, so no test can read what `present()` put on screen. The flip of the present blit is checked against the fake driver (`opengl_swapchain_test.cpp`). After a change to presentation, run `teserra_textured_quad`: the red marker of its image must be in the top-left corner of the quad and the "F" upright. On a new backend or platform, this check is part of the first hardware run.

## Snapshot tests

- Render a scene to an offscreen target at a fixed resolution, read back RGBA8, compare with `tests/golden/<test>.png`. The harness is `tests/snapshot/` (`teserra_snapshot_tests`, #111): `SnapshotRenderer` owns a hidden-window App on the tests' GPU backend and an `Rgba8Unorm` 160×90 output, and `render(record)` runs one frame and reads it back. `checkSnapshot(name, image, tolerance)` compares the result. Snapshots today: `clear`, `triangle`, `textured_quad`, `sprites`, `tilemap`. Like every GPU test, they skip without a driver and run on llvmpipe in CI.
- Comparison: per-channel tolerance (default 2/255) and maximum differing pixel ratio (default 0.1%), configurable per test because software and hardware rasterizers differ slightly. Prefer scenes that avoid driver-dependent filtering (nearest sampling, axis-aligned quads).
- On failure, the actual image and a diff image are written to `tests/golden/_actual/` and `_diff/` (git-ignored) and uploaded as CI artifacts.
- Updating goldens: run the test binary with `--update-goldens` (`teserra_snapshot_tests --update-goldens "[snapshot]"`), review the image change in the PR (GitHub renders PNG diffs). A golden update without an explanation in the PR description is rejected. CI uploads `_actual/` and `_diff/` as the `<job>-snapshots` artifact when a test fails.

## Example smoke runs

Every example accepts `--frames N --hidden-window`; CI (GPU job) runs each for 120 frames and fails on non-zero exit, assertion or `Error`-level log. This keeps examples from rotting. `teserra_add_smoke_run(<name> TARGET <target> FRAMES <n> [SLOW_FRAME_MS <ms>] [ARGS <arg>...])` (`cmake/TeserraTesting.cmake`) adds `examples.<name>` (ARGS go on its command line, such as Lantern Rush's `--autoplay`), with `SLOW_FRAME_MS` also `examples.<name>.slow_frames`, the same run with every frame that many milliseconds long (`--frame-time`, `AppConfig::frameTime`), so bugs that only long frames show fail on every machine (#939), and with `TESERRA_WITH_DEBUG_UI` also `examples.<name>.debug_ui`, the same run with `--debug-ui`, so the debug UI is drawn over every example (#298). Smoke runs pass `--no-audio` (#314): the audio engine mixes offline, so running the tests plays no sound.

## Coverage

The `Coverage` workflow (#144) builds the portable modules (core, ecs, scene, rhi with the null backend, platform without its window backend) with Clang's source-based coverage (`linux-clang-coverage`), runs their tests, and publishes the result: a table of line, function and region coverage per module in the job summary (`tools/scripts/coverage_summary.py`), and the HTML report with a per-file `coverage.txt` as the `coverage` artifact. Test code, generated and third-party code are left out. It runs on pushes to `main` that touch the engine or the tests, by hand, and on pull requests that change the workflow or the presets. There are no thresholds: the report is for finding untested code, not a gate.

## Benchmarks

Separate from tests, see [benchmarking policy](../architecture/memory-and-performance.md#benchmarking-policy).

## What every PR needs

| Change | Required tests |
|---|---|
| Bug fix | Regression test that fails before the fix |
| New core/ecs/assets/scene logic | Unit tests for normal and error paths |
| New RHI feature | Validation tests (null backend) + a GPU test or example exercising it |
| Renderer feature | Null-backend command test; snapshot test once the snapshot harness exists |
| Public API change | Example or test using the new API; dream code in [public-api.md](../architecture/public-api.md) updated if affected |
| Performance change | Benchmark before/after (not a test) |
