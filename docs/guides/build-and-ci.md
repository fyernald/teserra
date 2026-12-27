# Build and CI

How Teserra is built locally and in GitHub Actions. Decisions: [ADR-0003](../adr/0003-cmake-and-vcpkg-manifest-mode.md), [ADR-0002](../adr/0002-cpp20-language-standard.md).

> **Status:** this describes the target setup that the first iteration implements. Commands below become valid as the corresponding issues land.

## Prerequisites (Windows)

`tools/setup/setup.sh` checks and installs all of these. Run it from Git Bash in the clone (Git for Windows is its one prerequisite):

- It checks the system (Windows and Git Bash, about 10 GB free, internet access), git, Python 3.10+ (and recognizes the Microsoft Store `python` shortcut), Visual Studio 2022 17.8+ or 2026 with the C++ tools and CMake (through `vswhere`), vcpkg (the Visual Studio component or `VCPKG_ROOT`), a Windows SDK, and clang-format 22.1.3 / clang-tidy 22.1 (from Visual Studio or pip).
- It installs what is missing: Python 3.13 from python.org for the current user, the Visual Studio 2022 Build Tools (C++ workload, CMake, vcpkg, SDK) through Microsoft's bootstrapper, and the LLVM tools with pip. Downloads show the item, a progress bar, the size, the speed and the time left; installers run only with a valid Authenticode signature of their publisher (Python Software Foundation, Microsoft Corporation).
- Each problem is printed with a fix and repeated in a summary; the exit code is 1 if anything is missing. Then it configures, builds and tests the `windows-msvc-debug` preset in the Visual Studio developer environment.
- Options: `--check` (report only), `--yes` (no questions), `--skip-llvm`, `--skip-configure`, `--skip-tests`. Running it again is safe. CI lints it with `shellcheck` and runs `--check --skip-llvm` on `windows-latest`.

By hand:

- Visual Studio 2022 17.8+ (or Visual Studio 2026) with "Desktop development with C++" (includes MSVC, CMake, Ninja, and vcpkg), **or** standalone MSVC Build Tools + CMake ≥ 3.28 + Ninja.
- vcpkg: either the copy bundled with Visual Studio or a standalone clone. Set `VCPKG_ROOT` to its directory. The Visual Studio developer prompts set it to the bundled copy automatically.
- git on `PATH` (vcpkg fetches the pinned port versions with it).
- Optional: LLVM 17+ for `clang-cl`, `clang-format`, `clang-tidy` (the Visual Studio component "C++ Clang tools for Windows" provides all three).
- A GPU and driver supporting OpenGL 4.5 core.

## Prerequisites (Linux)

Supported: Ubuntu 24.04 and 26.04 LTS with GCC 14.3+ or Clang 18+, X11 or Wayland ([ADR-0026](../adr/0026-linux-support-targets.md)). On Ubuntu:

```bash
sudo apt install build-essential cmake ninja-build git curl zip unzip tar pkg-config \
  libxinerama-dev libxcursor-dev xorg-dev libglu1-mesa-dev \
  libwayland-dev libxkbcommon-dev wayland-protocols extra-cmake-modules
sudo apt install clang   # needed on Ubuntu 24.04, optional on 26.04
git clone https://github.com/microsoft/vcpkg ~/vcpkg && ~/vcpkg/bootstrap-vcpkg.sh -disableMetrics
export VCPKG_ROOT=~/vcpkg   # and in ~/.bashrc
```

- The second line of packages is what vcpkg's `glfw3` needs to build its X11 backend, the third its Wayland backend (vcpkg builds `wayland` itself).
- A desktop session with an OpenGL 4.5 driver runs everything. Without one, `xvfb-run` and Mesa (`xvfb libgl1-mesa-dri`) run the GPU tests and the examples headless, as CI does.
- `tools/setup/setup.sh` is Windows-only for now.

## One-command build

Run from a **Developer PowerShell for VS** (`-Arch amd64`) or an **x64 Native Tools Command Prompt**, so that MSVC and Ninja are on `PATH`. Visual Studio, VS Code (CMake Tools) and CLion set this environment up themselves when they open the presets.

```bash
cmake --workflow --preset windows-msvc-debug
```

On Linux, from any terminal: `cmake --workflow --preset linux-gcc-debug` (Ubuntu 26.04) or `cmake --workflow --preset linux-clang-debug` (24.04 and 26.04). Tests that need a window or a GPU skip themselves without a display; run them in a desktop session or under `xvfb-run -a`.

The workflow preset configures, builds and runs tests. If `VCPKG_ROOT` is missing, configuration stops with a one-line message saying so. Individual steps:

```bash
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

The first configure builds dependencies through vcpkg (several minutes). Later builds reuse the vcpkg binary cache.

## CMake structure

```text
CMakeLists.txt                 # project(), options, add_subdirectory(engine/...), examples, tests
cmake/TeserraModule.cmake      # teserra_add_module(), teserra_link_third_party(), layer check
cmake/TeserraWarnings.cmake    # teserra_set_warnings(<target>) per compiler
cmake/TeserraShaders.cmake     # teserra_add_shaders(<target> SOURCES ...)
cmake/TeserraAssets.cmake      # teserra_copy_assets(<target>): assets/ next to the executable
cmake/TeserraLocalization.cmake # teserra_check_localization(<target>): language tables checked when building
cmake/TeserraPack.cmake        # teserra_pack_assets(<target>): assets.tpak next to the executable
cmake/TeserraSteam.cmake       # teserra_steam_library(), teserra_steam_build_scripts(): shipping on Steam
cmake/TeserraTesting.cmake     # teserra_add_test(), _header_check(), _compile_fail_test(), _abort_test()
cmake/TeserraChecks.cmake      # format, format-check and check targets (tools/scripts/*.py)
cmake/TeserraToolchain.cmake   # toolchain used by the presets: checks VCPKG_ROOT, includes vcpkg
engine/<module>/CMakeLists.txt # one module = one target
tools/shaderc/                 # teserra_shaderc, the build-time shader compiler (host tool)
tools/langcheck/               # teserra_langcheck, the build-time language table check (host tool)
```

### Options

| Option | Default | Effect |
|---|---|---|
| `TESERRA_BUILD_TESTS` | `ON` (top-level project) | Unit, integration and GPU test executables |
| `TESERRA_BUILD_EXAMPLES` | `ON` (top-level project) | `examples/*` |
| `TESERRA_BUILD_BENCHMARKS` | `OFF` | `benchmarks/*`, and `examples/perf_baseline` when the examples are off |
| `TESERRA_INSTALL` | `ON` (top-level project) | Install rules and the CMake package, `find_package(Teserra)` ([installing Teserra](#installing-teserra)) |
| `TESERRA_WARNINGS_AS_ERRORS` | `OFF` locally, `ON` in CI presets | `/WX` / `-Werror` |
| `TESERRA_WINDOW_BACKEND` | `GLFW` | Window backend of `teserra_platform` (GLFW is the only one in v1) |
| `TESERRA_ENABLE_ASSERTS` | `DEFAULT` (on for Debug/RelWithDebInfo) | `TESERRA_ASSERT` active; `ON` / `OFF` force it for every configuration |
| `TESERRA_ENABLE_PROFILING` | `OFF`, `ON` in the profile presets | Tracy behind the `TESERRA_PROFILE_*` macros, with GPU zones in the OpenGL backend (vcpkg feature `profiling`: Tracy 0.13.1, on-demand; [memory and performance](../architecture/memory-and-performance.md#profiling)) |
| `TESERRA_RHI_OPENGL` | `ON` | OpenGL backend |
| `TESERRA_WITH_DEBUG_DRAW` | `ON` | Debug draw (`renderer::DebugDrawList`); `OFF` compiles its calls to nothing ([renderer.md](../architecture/renderer.md#debug-draw)) |
| `TESERRA_PORTABLE_ONLY` | `OFF`, `ON` in the `linux-*-portable` presets | Only the modules without OS or GPU code: `core`, `ecs`, `scene`, `rhi` + null backend and the portable part of `platform` (no OS services, no window backend, no tests that need a `Platform`). Skips `teserra_shaderc`, `assets`, `renderer`, `engine`, the examples and the build-system tests, and turns off the default vcpkg feature `engine` (glfw3, glslang, spirv-cross, stb). For the Linux job before the Linux port |
| `TESERRA_RHI_VULKAN` | `OFF` | Future Vulkan backend |
| `TESERRA_SHADER_VALIDATION` | `OFF` locally, `ON` in `ci-windows` | SPIR-V validation of `teserra_shaderc`'s output in its tests (vcpkg feature `shader-validation`, SPIRV-Tools; about 15 minutes to build once) |
| `TESERRA_WITH_DEBUG_DRAW` | `ON` | Debug draw API compiled in |
| `TESERRA_RELEASE_SYMBOLS` | `ON` (top-level project) | Debug symbols in Release builds, for crash reports of released builds (`cmake/TeserraSymbols.cmake`, [release symbols](#release-symbols)) |
| `TESERRA_ENABLE_SANITIZERS` | `OFF`, `ON` in the asan presets | AddressSanitizer for every target (`cmake/TeserraSanitizers.cmake`): MSVC's `/fsanitize=address`, or ASan + UBSan on Clang/GCC ([sanitizers](#sanitizers)) |

When Teserra is consumed as a subproject ([using Teserra in your game](#using-teserra-in-your-game)), tests and examples default to `OFF`.

Each option is added together with the feature it controls; until then, CMake reports a manually specified option as unused.

### Modules and the layer check

Every engine module is declared in its own `engine/<module>/CMakeLists.txt`:

```cmake
teserra_add_module(core LAYER 0
    PUBLIC_HEADERS include/teserra/core/types.hpp
    SOURCES src/version.cpp
)
teserra_link_third_party(core PRIVATE spdlog::spdlog)
```

`teserra_add_module()` creates the static library `teserra_<name>` and the alias `Teserra::<Name>`, applies `cxx_std_20` (no extensions, no module scanning) and the warning set from `teserra_set_warnings()`, makes `include/` the public include directory (a `HEADERS` file set) and `src/` the private one, and links every `DEPENDS` module `PUBLIC`. Modules are added in layer order from the root `CMakeLists.txt`. Configuration fails when a dependency is unknown or not in a strictly lower layer:

```text
Layer violation: module 'core' (layer 0) must not depend on module 'platform' (layer 1). ...
```

The rule is tested by configuring the fixture project in `tests/cmake/layer_rule/` (CTest label `cmake`).

Modules that an option can leave out of the build, such as RHI backends, are named in `OPTIONAL_DEPENDS`: one that exists is linked and layer-checked like `DEPENDS`, and the module's sources see `TESERRA_HAS_<MODULE>` as 1 or 0. The engine uses it for the backends it passes to `rhi::createDevice()`:

```cmake
teserra_add_module(engine LAYER 6
    DEPENDS core platform rhi
    OPTIONAL_DEPENDS rhi_opengl   # TESERRA_HAS_RHI_OPENGL in app.cpp
    ...
)
```

The include check reads `OPTIONAL_DEPENDS` like `DEPENDS`.

### Presets

| Preset | Toolchain | Use |
|---|---|---|
| `windows-msvc-debug` / `windows-msvc-release` | MSVC + Ninja | Default local development |
| `windows-clang-debug` | clang-cl + Ninja | Second compiler, clang-tidy |
| `windows-msvc-profile` | MSVC, `RelWithDebInfo`, `TESERRA_ENABLE_PROFILING` | Tracy sessions: start the program, then connect Tracy 0.13.1 |
| `windows-msvc-asan` | MSVC Debug, `TESERRA_ENABLE_SANITIZERS` | Memory error hunting; run the tests from a developer prompt, which has the ASan runtime on `PATH` |
| `ci-windows-asan` | The asan build with warnings as errors and JUnit output | The `Sanitizers` workflow |
| `ci-windows` | MSVC Debug, warnings as errors, SPIR-V validation, JUnit output | GitHub Actions |
| `ci-windows-release` | MSVC Release, warnings as errors, JUnit output: warnings only Release shows, such as a parameter used only in an assertion message. Without the debug UI (`TESERRA_WITH_DEBUG_UI=OFF`), so CI builds everything with no ImGui code too | GitHub Actions |
| `ci-windows-profile` | The profile build with warnings as errors and JUnit output, so the Tracy configuration keeps building and passing | GitHub Actions |
| `linux-gcc-debug`, `linux-clang-debug` | GCC 14.3+ / Clang 18+ + Ninja | Local development on Linux (on Ubuntu 24.04, use `linux-clang-debug`: its GCCs are too old) |
| `ci-linux-gcc`, `ci-linux-clang` | GCC / Clang Debug, warnings as errors, SPIR-V validation, JUnit output | The `linux` jobs |
| `linux-gcc-portable`, `linux-clang-portable` | GCC / Clang Debug, warnings as errors, `TESERRA_PORTABLE_ONLY`: no window backend | The `linux-portable` job (GCC) |
| `linux-clang-asan` | Clang Debug, `TESERRA_ENABLE_SANITIZERS`: ASan, UBSan and LeakSanitizer | Memory error, leak and undefined behavior hunting on Linux |
| `ci-linux-asan` | The Linux asan build with warnings as errors and JUnit output | The `Sanitizers` workflow (#596) |
| `linux-clang-coverage` | `linux-clang-portable` with `-fprofile-instr-generate -fcoverage-mapping`; its test preset writes the profiles to `build/linux-clang-coverage/profiles/` | The `Coverage` workflow ([coverage](testing-strategy.md#coverage)) |

Every preset builds into `build/<preset>/` and exists as a configure, build, test and workflow preset with the same name. Windows presets use the `x64-windows` vcpkg triplet, Linux presets `x64-linux`; presets only show up on their host OS. Test presets run four tests at a time (#874), the cores of a GitHub runner: each Catch2 test case is a CTest test of its own, and the suite took 414 s one at a time and 126 s four at a time on a 16-thread machine. A test that cannot share the machine with others gets a `RESOURCE_LOCK` (the build tree, an example's log file) or `RUN_SERIAL`; `ctest --preset <preset> -j <n>` overrides the count.

Personal tweaks go in `CMakeUserPresets.json` next to `CMakePresets.json`. It is git-ignored and can inherit from the shared presets, for example:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "my-debug",
      "inherits": "windows-msvc-debug",
      "cacheVariables": { "TESERRA_BUILD_EXAMPLES": "OFF" }
    }
  ]
}
```

### vcpkg

- `vcpkg.json` lists dependencies; optional ones are features mapped to CMake options before `project()` (`tests` → catch2 when `TESERRA_BUILD_TESTS` is on, `shader-validation` → spirv-tools when `TESERRA_SHADER_VALIDATION` is on; `profiling` → tracy when `TESERRA_ENABLE_PROFILING` is on). The shader compiler's glslang and SPIRV-Cross and the font compiler's msdfgen are always needed.
- `vcpkg-configuration.json` pins the baseline: the default registry is the `microsoft/vcpkg` git repository at a fixed commit, so every machine resolves the same port versions whether it uses the Visual Studio copy of vcpkg or a standalone clone of any age. Updating it is a separate PR titled `build: bump vcpkg baseline` with a full CI run.
- Presets reach vcpkg through `cmake/TeserraToolchain.cmake`, which checks `VCPKG_ROOT` and then includes `$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake`.
- Never add a dependency without an ADR ([ADR index](../adr/README.md#when-an-adr-is-required)).

Pinned baseline: [`9e593bb`](https://github.com/microsoft/vcpkg/commit/9e593bb18ea69cc5095e012465dcd675a822ed0d) (vcpkg release `2026.07.29`). Resolved versions:

| Port | Version | Used by | Feature |
|---|---|---|---|
| `glm` | 1.0.3 | core (math, iteration 2) | - |
| `spdlog` | 1.17.0#1 | core (logging, iteration 2) | - |
| `fmt` | 12.2.0#1 | transitively through spdlog | - |
| `tl-expected` | 1.3.1 | core (`Result`, iteration 2) | - |
| `glfw3` | 3.4#1 | platform (windows, OpenGL context, iteration 3) | - |
| `stb` | 2024-07-29#1 | assets (stb_image 2.30, image decoding, iteration 7) | - |
| `imgui` | 1.92.8#1 (`docking-experimental`) | debug_ui (the debug tools, iteration 18) | `debug-ui` (`TESERRA_WITH_DEBUG_UI`, ON by default) |
| `catch2` | 3.15.3 | tests | `tests` |
| `glslang` | 16.4.0 | `teserra_shaderc` (GLSL to SPIR-V, iteration 6) | - |
| `spirv-cross` | 1.4.350.1 | `teserra_shaderc` (reflection, GLSL for OpenGL, iteration 6) | - |
| `spirv-tools` | 1.4.350.1 | `teserra_shaderc` tests (SPIR-V validation) | `shader-validation` |
| `spirv-headers` | 1.4.350.1 | transitively through spirv-tools | `shader-validation` |

## Using Teserra in your game

A game adds Teserra to its own CMake project with `add_subdirectory()` or FetchContent and links `Teserra::Engine`. [`templates/minimal_game`](../../templates/minimal_game/README.md) is a complete starting point: copy the directory, then

```sh
cmake --workflow --preset debug     # configure and build in one command
build/debug/minimal_game
```

Its `CMakeLists.txt` is the whole recipe:

```cmake
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)  # no C++20 modules: Clang would need clang-scan-deps

include(FetchContent)
FetchContent_Declare(teserra
    GIT_REPOSITORY https://github.com/fyernald/teserra.git
    GIT_TAG v0.3.5
    GIT_SHALLOW TRUE
    SYSTEM)                          # Teserra's headers do not get the game's warning flags
FetchContent_MakeAvailable(teserra)

add_executable(minimal_game src/main.cpp)
target_compile_features(minimal_game PRIVATE cxx_std_20)
target_link_libraries(minimal_game PRIVATE Teserra::Engine)
teserra_copy_assets(minimal_game)    # assets/ next to the executable, where assets:// points
```

- **Dependencies.** vcpkg reads only the top-level project's manifest, so the game's `vcpkg.json` lists the libraries Teserra builds with: those of Teserra's `vcpkg.json` and its default feature `engine`. The game's `vcpkg-configuration.json` uses Teserra's baseline. The test `cmake.template.manifest_matches` keeps the template's two files in step with Teserra's.
- **Nothing leaks.** As a subproject, Teserra builds no tests, examples or benchmarks and leaves the parent's flags alone: its warnings are `PRIVATE` to its targets, and `TESERRA_WARNINGS_AS_ERRORS` and `TESERRA_ENABLE_SANITIZERS` change only Teserra's directory. `cmake.subproject.options_do_not_leak` configures a parent project with both on and fails if a parent variable or directory property changed, or if an engine target passes compile or link options on, other than the core's `-ffp-contract=off`: a game's own code has to round like the engine for replays to repeat (#983).
- **Helpers.** The root `CMakeLists.txt` includes Teserra's CMake helpers, so the game can call `teserra_copy_assets()`, [`teserra_add_shaders()`](#shaders-in-cmake), [`teserra_check_localization()`](#language-table-check) and `teserra_set_warnings()`.
- **No module scanning.** Teserra does not use C++20 modules. Without `CMAKE_CXX_SCAN_FOR_MODULES OFF`, CMake 3.28+ scans the game's C++20 sources for them with the compiler's scanner, which Clang ships separately (`clang-scan-deps`, not in Ubuntu's `clang` package): the build fails with `CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS-NOTFOUND`. Found by following the getting-started guide on a clean Ubuntu 24.04 (#318).
- **A local clone.** `-DFETCHCONTENT_SOURCE_DIR_TESERRA=<clone>` builds against a clone instead of the tag; CI builds the template this way against the commit under test.

```cmake
teserra_copy_assets(<target> [SOURCE_DIR <dir>] [DESTINATION <dir>])
```

Copies the files under `SOURCE_DIR` (default `assets`) into `DESTINATION` (default `assets`) in the target's output directory, before every build of the target and only where they changed, so an edited asset needs no reconfigure. Files deleted from `SOURCE_DIR` stay in the output until it is cleaned. The examples with assets use it too.

```cmake
teserra_pack_assets(<target> [SOURCE_DIR <dir>] [OUTPUT <file>])
```

The export counterpart ([ADR-0035](../adr/0035-pack-files-and-mods.md)): packs the files under `SOURCE_DIR` (default `assets`) with [`teserra_pack`](#pack-tool) into `OUTPUT` (default `assets.tpak`, a relative path that ends in `.tpak`) in the target's output directory, where the App mounts `assets://` from it. A game calls it instead of `teserra_copy_assets()` for its export. A target has one pack: a second call for the same target fails configuration. The pack is made again when a file of the directory changes, is added or is removed, or when the tool changes; a build without such a change packs nothing. It needs the tool in the build, so it is not available with `TESERRA_PORTABLE_ONLY`.

## Installing Teserra

A build installs the engine as a CMake package (#143), so a game can use it without building Teserra itself:

```sh
cmake --workflow --preset windows-msvc-release           # or linux-clang-release: configure and build
cmake --install build/windows-msvc-release --prefix C:/sdk/teserra
```

```cmake
find_package(Teserra 0.3 REQUIRED)                       # CMAKE_PREFIX_PATH holds C:/sdk/teserra
target_link_libraries(game PRIVATE Teserra::Engine)
```

- **What is installed** (GNUInstallDirs layout): the static libraries of every module and of the vendored OpenGL loader in `lib/`, the public headers (and the generated `<teserra/core/version.hpp>`) in `include/`, `lib/cmake/Teserra/` with `TeserraConfig.cmake`, `TeserraConfigVersion.cmake` and `TeserraTargets.cmake`, and `LICENSE` and `THIRD_PARTY_NOTICES.md` in `share/doc/teserra/`. The targets have the build tree's names: `Teserra::Core`, ..., `Teserra::Engine`.
- **Versions.** Before 1.0 a minor version may break the API, so `find_package(Teserra 0.3)` accepts 0.3.x only (`SameMinorVersion`).
- **Dependencies.** The libraries are static, so the game links what they link: `TeserraConfig.cmake` finds the packages this build used (glm, tl-expected, spdlog, box2d, glfw3, yyjson, lz4, imgui with the debug UI, Tracy with profiling, Threads on Linux). They must be where the game looks for packages: the same vcpkg triplet and baseline Teserra was built with (the game's `vcpkg.json` lists them, as [the template](#using-teserra-in-your-game) does), or the system's. stb and miniaudio are compiled into the libraries.
- **Same configuration.** Install the configuration the game builds: MSVC does not mix Debug and Release libraries. On Windows, vcpkg's GLFW, spdlog, fmt, yyjson, LZ4 and Box2D are DLLs; copy them next to the game, for example with `$<TARGET_RUNTIME_DLLS:game>` in a post-build step.
- `Teserra_WITH_DEBUG_UI` tells whether the installed engine has the debug UI; `TESERRA_WITH_DEBUG_UI` is a compile definition of `Teserra::Engine` as in the build tree.
- **Not installed yet:** the shader compiler, the pack tool and the CMake helpers (`teserra_add_shaders()`, `teserra_copy_assets()`, `teserra_pack_assets()`), for games with shaders of their own: until then, build Teserra with the game (above).
- `cmake.install.find_package` installs the build into a scratch prefix, checks that no private header is installed, refuses another minor version, then builds and runs a program against the package (`tests/cmake/install_consumer`). It runs in every CI build with tests, on Windows and Linux.
- `TESERRA_INSTALL` is off when Teserra is a subproject, so a game's own `cmake --install` does not install the engine.

## Shader compiler

`teserra_shaderc` (`tools/shaderc/`) compiles shaders at build time ([ADR-0017](../adr/0017-shader-pipeline.md)). It is a host tool built with the engine; games do not link it. It compiles GLSL 450 (Vulkan dialect) to SPIR-V with glslang, reflects it and emits GLSL for OpenGL with SPIRV-Cross, and writes one [`.tshader` blob](../architecture/rhi.md#tshader-blobs) per shader. [`teserra_add_shaders()`](#shaders-in-cmake) runs it from CMake. The tool links `teserra_rhi` for the blob format, so `teserra_rhi` itself cannot compile shaders with it.

```text
teserra_shaderc <input.vert|.frag|.comp> -o <output.tshader> [-I <dir>]... [-D <name>[=<value>]]...
                [--depfile <file>] [--diagnostics msvc|gcc]
```

- The stage comes from the extension. `#include "x"` is resolved next to the including file, then in the `-I` directories; `#include <x>` only in the `-I` directories. Shaders need no `#extension` line for it.
- Every shader sees `TESERRA_SHADER` and its stage macro (`TESERRA_STAGE_VERTEX`, `_FRAGMENT`, `_COMPUTE`) defined to 1, plus the `-D` macros.
- Errors and warnings go to stderr with absolute paths, as `file(line): error: message` on Windows (Visual Studio) and `file:line: error: message` elsewhere; `--diagnostics` picks one. Errors in an included file name that file.
- Resources the RHI cannot bind are errors that name the resource, without a line (SPIR-V has no line numbers): sets above 3 or bindings above 7, two resources at one binding, resource arrays, separate textures and samplers (use `sampler2D`), storage images, push-constant blocks over 128 bytes or with members whose std430 and std140 layouts differ ([push constants](../architecture/rhi.md#push-constants)), and vertex inputs that are matrices or not 32-bit floats or integers.
- `--depfile` writes a Makefile-style depfile (the input and every included file) after a successful compile, for build dependency tracking.
- Exit codes: 0 on success, 1 when the shader has errors, 2 for usage and I/O errors. On failure the output file and the depfile are removed, so the build never sees stale ones.
- The blob's SPIR-V is SPIR-V 1.5 for Vulkan 1.2. With `TESERRA_SHADER_VALIDATION`, the tests (`teserra_shaderc_tests`, CTest label `shaderc`) check it with SPIRV-Tools' validator, the checks of `spirv-val`; without it those tests are skipped.

### Shaders in CMake

`cmake/TeserraShaders.cmake` (included by the root `CMakeLists.txt`, so a game that adds Teserra with `add_subdirectory()` can call it too):

```cmake
teserra_add_shaders(<target>
    SOURCES <file.vert|.frag|.comp>...
    [EMBED [NAMESPACE <namespace>] [HEADER <path>]]
    [OUTPUT_DIRECTORY <dir>]
    [INCLUDE_DIRECTORIES <dir>...]
    [DEFINES <name>[=<value>]...])
```

- Each source becomes a `.tshader` blob when `<target>` is built. It is recompiled when the source, a file it includes (tracked through the tool's depfile) or the tool changes; otherwise a build does no shader work. A shader error fails the build with the tool's `file(line): error:` line.
- **Files** (default): blobs go to `<OUTPUT_DIRECTORY>/<source path>.tshader` (default `${CMAKE_CURRENT_BINARY_DIR}/shaders`), for a game to load.
- **`EMBED`**: the blobs are compiled into `<target>`. The generated header `<HEADER>` (default `<target>/shaders.hpp`) declares one constant per shader in `<NAMESPACE>` (default `shaders`), named after the file: `triangle.vert` → `kTriangleVert`.
  - Each constant is an `extern const std::span<const std::byte>` whose data is 4-byte aligned, so SPIR-V can be used in place.
  - Every shader is its own generated translation unit, so editing one recompiles only that one.
  - Two shaders with the same file name in one call are a configure error.
  - The blobs and generated sources live in `${CMAKE_CURRENT_BINARY_DIR}/tsh/<hash>/`, where `<hash>` is the first 8 hex digits of the SHA-1 of the target name. The short directory keeps deep build directories within Windows' path limit.
- **Path length (Windows):** a generated file whose path would have 260 characters or more fails configuration. The message names the file and its length. Use a shorter build directory then, for example a clone at `C:/src/teserra`.
- `INCLUDE_DIRECTORIES` (relative to the current source directory) and `DEFINES` become the tool's `-I` and `-D`. The engine's shader headers are searched after them, so a game's shaders can `#include <teserra/camera.glsl>`, the camera block that a [sprite material](../architecture/renderer.md#sprite-materials)'s vertex shader needs. Call the function in the directory that defines `<target>`.
- `teserra_rhi` cannot use it: the tool links `teserra_rhi`.

`examples/rhi_triangle` embeds its two shaders this way. The build-system test `cmake.shaders.incremental` (labels `cmake`, `shaderc`) checks a scratch copy of the fixture in `tests/cmake/shaders/project/`:

- full, no-op and incremental builds after touching an include and after touching a shader;
- a shader error failing the build;
- duplicate names failing configuration;
- embedded blobs in `tsh/<hash>/`.

`cmake.shaders.path_length` (Windows) checks that a generated path of 259 characters passes and one of 260 fails configuration with the message.

## Font compiler

`teserra_fontc` (`tools/fontc/`, #380, [ADR-0031](../adr/0031-text-msdf-fonts.md)) turns a TrueType or OpenType font into a `.tfont` file: an MSDF glyph atlas (32 px per em, a 4-pixel distance range, a one-texel gutter) with the metrics, glyphs and kerning of `renderer::FontData`. It reads outlines with stb_truetype and generates the distance fields with msdfgen's core (vcpkg `msdfgen` without default features); games do not link either.

```
teserra_fontc <input.ttf|.otf> -o <output.tfont> [--ranges 32-126,160-255,0xFFFD] [--px 32] [--range 4] [--atlas-width 1024]
```

Exit codes: 0 success, 1 the font could not be read or compiled (the reason on stderr as `file: error: message`), 2 bad arguments or an unwritable file. A failure removes the output, so the build never sees a stale `.tfont`.

### Fonts in CMake

```cmake
teserra_add_fonts(my_game SOURCES fonts/Title.ttf)                     # -> assets://fonts/Title.tfont
teserra_add_fonts(my_game EMBED SOURCES fonts/Hud.ttf RANGES "32-126")  # -> fonts::kHudTtf in <my_game/fonts.hpp>
```

Without `EMBED` the `.tfont` files go to `assets/fonts` in the target's output directory (or `OUTPUT_DIRECTORY`); with `EMBED` they are compiled into the target, and a generated header declares one `std::span<const std::byte>` per font, named after the file, for `renderer::FontData::read()`. A font is recompiled when it or the tool changes. The engine embeds its default font, Atkinson Hyperlegible (SIL OFL 1.1, `engine/engine/fonts/OFL.txt`), this way: `engine::defaultFontBytes()`.

## Language table check

`teserra_langcheck` (`tools/langcheck/`, #594) reads a game's language tables with the engine's `Localizer` ([ecs.md](../architecture/ecs.md#localization)) and fails when one does not read, two are the same language, or a language lacks a key of the reference language, the one the game's text is written in first. It prints one line per problem, `table: error: message`, and nothing when the tables are complete.

```
teserra_langcheck --reference <language> [--allow-missing <language>:<key>]... <table.tlang>...
```

Exit codes: 0 complete, 1 a problem with the tables, 2 bad arguments, an unreadable file or no table of the reference language. A key a language lacks on purpose, which falls back at run time, is named with `--allow-missing`; one that no longer applies is a warning, so it gets removed.

It also checks [markup](../architecture/renderer.md#text) (#956). A text of the reference language with at least one valid tag, such as `[color=gold]`, is a text with markup: a tag that is not valid is then an error in every language, and so is a translation that lacks a tag of the reference, has another one, or does not close one. A translation may use a tag more often than the reference, since word order differs, and the plural forms of a key count together. A text whose reference has no tag is not checked, because its brackets may be plain text.

```cmake
teserra_check_localization(my_game REFERENCE en)                       # every *.tlang in assets/lang
teserra_check_localization(my_game REFERENCE en DIRECTORY text ALLOW_MISSING de:credits.thanks)
```

The check runs before the target builds and again when a table or the tool changes, so a missing translation fails the build rather than showing the reference text to players. `TABLES <file>...` names the tables instead of a directory, for tables still named `.json`. [`examples/localization`](../../examples/localization/CMakeLists.txt) checks its three tables this way.

## Pack tool

`teserra_pack` (`tools/pack/`, #585, [ADR-0035](../adr/0035-pack-files-and-mods.md)) packs the files of a directory into a `.tpak` pack for an exported game, and looks into packs. It links `teserra_assets` for the format ([assets.md](../architecture/assets.md#pack-files)); games do not link it.

```
teserra_pack create <directory> <output.tpak>
teserra_pack list <pack.tpak>
teserra_pack extract <pack.tpak> <directory>
teserra_pack verify <pack.tpak>
```

- **`create`** packs every file below the directory under its relative path. Files that are compressed already (PNG, JPEG, OGG, MP3, FLAC, TrueType and OpenType fonts, WOFF, ZIP) and files whose sidecar `<file>.asset.json` has `"stream": true` are stored as they are; the others are compressed with LZ4 when that saves an eighth. Sidecars are packed too, since the loaders read them. The output depends only on the files: no timestamps, a fixed order and fixed settings.
- **`list`** prints one line per entry (size, stored size, codec, content hash, path) and the totals; **`extract`** writes the entries back below a directory; **`verify`** reads every entry and checks its content hash.
- **Exit codes:** 0 success, 1 a pack that could not be written or is damaged (the reason on stderr), 2 bad arguments or a file that could not be written. A failed `create` removes its output, so the build never sees a stale pack.

## Player

`teserra_player` (`tools/player/`, #1025, [ADR-0054](../adr/0054-projects-and-the-player.md)) runs a project made in the editor with the engine alone: `teserra_player path/to/game.tproject`, or with no argument the `game.tproject` beside it, which is how an export starts. The editor's build builds it and copies it, `LICENSE` and `THIRD_PARTY_NOTICES.md` next to `teserra_editor_app`, where File > Export game takes them from ([projects](../architecture/editor.md#projects)).

## Layer and leak checks

Run locally with `cmake --build --preset <preset> --target check` (or one of `layer-check`, `leak-check`, `format-check`), or run the scripts directly with Python 3; CI runs the scripts in the `checks` job. CMake looks for Python when it configures; if the interpreter in its cache was removed (a deleted virtual environment), it warns and finds another one, so the check targets and the `tools.scripts` test do not silently disappear. They print `path:line:col: error: message [rule]`, which CI turns into annotations on the pull request.

| Check | Tool | Fails when |
|---|---|---|
| Layer rule at configure time | `teserra_add_module(... LAYER n DEPENDS ...)` | A module depends on a module in the same or a higher layer |
| Include rule (`layer-include`) | `tools/scripts/check_layers.py` | A module includes `<teserra/<x>/...>` and `x` is neither the module itself nor a **direct** `DEPENDS` entry (transitive dependencies do not count). `<teserra/test/...>` is allowed only under a module's `tests/`, and so are the modules its `teserra_add_test(... DEPENDS ...)` links (the null backend in renderer tests, for example), which the module itself may not depend on |
| Backend leak (`gl-leak`, `vulkan-leak`) | `tools/scripts/check_gl_leaks.py` | GL names (`GL_*`, `gl[A-Z][a-z]*`, `GLuint`-style types, `GLAD_*`) or headers (`glad/`, `GL/`, `KHR/`, ...) outside `engine/rhi/backends/opengl/`; Vulkan names (`Vk*`, `vk*`) or headers outside `engine/rhi/backends/vulkan/` |
| Platform leak (`glfw-leak`, `win32-leak`) | same script | GLFW names or headers outside `engine/platform/src/glfw/`; Win32 headers (`<windows.h>`, ...) outside Windows-only platform files (a `windows/` directory or a `*_windows` file under `engine/platform/`) |
| glm leak (`glm-leak`) | same script | `glm::`, `GLM_*` or `<glm/...>` outside `engine/core/` |
| Flat binding leak (`flat-binding-leak`) | same script | `flatBinding`, OpenGL's single binding index for `(set, binding)`, outside `<teserra/rhi/shader_blob.hpp>` (with its source and test), `engine/rhi/backends/opengl/` and `tools/shaderc/` |
| TODO hygiene (`todo-issue`) | same script | `TODO` without `(#issue)` in a C++ comment or a CMake file |
| Format | `tools/scripts/check_format.py` (`clang-format --dry-run --Werror` per file) | Any file differs from the format |
| Static analysis | `tools/scripts/check_tidy.py` (`clang-tidy` with the repository's `.clang-tidy`) | A finding on a line the branch changes, or a compiler error in an analyzed translation unit |

Names are matched in code only: comments and string literals do not count, so `"glClear"` in a test or "GLFW" in a doc comment is fine; includes are matched in `#include` and `__has_include`. Third-party and generated code (`third_party/`, `generated/`, e.g. glad) and git-ignored files are skipped. Reviewed exceptions are listed with their reason in `EXCEPTIONS` of `check_gl_leaks.py` (today: `<windows.h>` in `engine/core/src/assert.cpp`, see ADR-0015). Each script has unit tests in `tools/scripts/tests/` (CTest `tools.scripts`); both scripts check the whole repository in well under a second.

**clang-tidy on changes.** `check_tidy.py` needs a configured build (for `compile_commands.json` and generated headers) and compares the working tree with the merge base of `--base` (default `origin/main`); untracked files count as changed. A changed source file is analyzed as it is built; a changed header through one translation unit that includes it directly, preferring its own module's. Only findings on changed lines are reported, so older findings in a file you touch do not fail your PR; compiler errors are always reported, since they stop the analysis. Files that no translation unit of that build covers (a Windows-only source on Linux, a header included only through other headers) are listed as not checked; compile-fail tests are skipped. Named files are checked whole:

```bash
python tools/scripts/check_tidy.py -p build/windows-msvc-debug                        # this branch's changes
python tools/scripts/check_tidy.py -p build/windows-msvc-debug engine/ecs/src/world.cpp
```

CI runs it on pull requests in `linux (clang, ubuntu-26.04)`, after the build, with clang-tidy 22.1.8 from PyPI (the 22.1 release nearest to the pinned clang-format) against the merge commit's base side (`--base HEAD^1`); findings become annotations on the PR. Each translation unit takes a few seconds, and they run in parallel.

## Sanitizers

`TESERRA_ENABLE_SANITIZERS` (#113) builds every Teserra target with AddressSanitizer: heap and stack buffer overflows, use after free and double frees stop the program with a report.

- **MSVC:** `/fsanitize=address`. `/RTC` checks are removed and incremental linking is off, because ASan works with neither. The vcpkg libraries are not instrumented, so the STL's container annotations (`_DISABLE_VECTOR_ANNOTATION`, `_DISABLE_STRING_ANNOTATION`, `_DISABLE_OPTIONAL_ANNOTATION`) are turned off: instrumented and plain code must agree on those layouts to link. That leaves out container-overflow reports; heap, stack and use-after-free checks stay. Tests need the ASan runtime (`clang_rt.asan_dynamic-x86_64.dll`) on `PATH`, which a Visual Studio developer environment provides.
- **Clang/GCC** (the Linux port): `-fsanitize=address,undefined` with frame pointers, UBSan errors fatal. LeakSanitizer is on with ASan there, so a leak at exit fails the test too. The test presets set `UBSAN_OPTIONS=print_stacktrace=1`, so a UBSan report shows where it happened. They also set `LSAN_OPTIONS` to read the suppressions in `tests/sanitizers/lsan.supp`. `cmake.install.find_package` links its game with `-fsanitize` too, since the installed static libraries need the sanitizer runtimes.
- **Proof it is on:** `sanitizers.use_after_free` (`tests/sanitizers/`) reads freed memory and passes only when ASan stops it with a `heap-use-after-free` report.
- **Known false positives:** none so far. The whole suite (669 tests, the GPU tests on an NVIDIA driver included) ran clean when the job was added. Add any found here with the suppression used and why.
- **Known leaks outside Teserra:** on Linux without a display, `glfwInit()` fails while it connects to X11 and libX11, which is not instrumented, keeps what it allocated. `tests/sanitizers/lsan.supp` suppresses that leak (`leak:_glfwConnectX11`), so the window and GPU tests skip there instead of failing. A new suppression goes in that file with its reason.

## Release symbols

`TESERRA_RELEASE_SYMBOLS` (#556) makes Release builds keep debug symbols, so that a crash report of a released build (#554, [platform-abstraction.md](../architecture/platform-abstraction.md#crash-capture)) resolves to functions, files and lines. The generated code stays the same: on the test executable of `platform`, every section has the same size with and without it, and only `.rdata` grows by the 200-byte debug directory.

- **MSVC:** `/Zi` for Release too (`CMAKE_MSVC_DEBUG_INFORMATION_FORMAT`, unless the build sets it, as CI's compiler cache does with `Embedded`), and the link `/DEBUG /OPT:REF /OPT:ICF /PDBALTPATH:%_PDB%`. `/DEBUG` alone would turn off the two optimizations; `/PDBALTPATH` records only the PDB's file name, not the build machine's path. A PDB lands next to each executable and DLL.
- **Clang/GCC:** `-g` for Release and `--build-id`. The release packaging moves the debug sections into `<executable>.debug` files with `objcopy` and ships the executables without them, with a `.gnu_debuglink` to their file.
- **Packaging:** `package_example.py --all-examples --symbols` writes the symbols archive beside the examples archive ([release artifacts](../process/release-process.md#release-artifacts)). It refuses a build without them.
- Off for a subproject: a game decides its own flags.

## GitHub Actions

Workflows live in `.github/workflows/`.

| Workflow / job | Trigger | Blocking | Content |
|---|---|---|---|
| `ci.yml` → `windows-msvc`, `windows-msvc-release`, `windows-msvc-profile` | push to `main`, PRs (release and profile: [full CI](#jobs-on-pull-requests) only) | **Yes** | Configure (`ci-windows` / `ci-windows-release` / `ci-windows-profile`), build all targets, run unit + integration tests, upload JUnit; in parallel. `windows-msvc` runs the suite once, on Mesa llvmpipe, with GPU tests and example smoke runs required ([testing strategy](testing-strategy.md#gpu-integration-tests)), and builds `templates/minimal_game` with Teserra from FetchContent (pointed at the checkout) and runs it on llvmpipe ([using Teserra in your game](#using-teserra-in-your-game)) |
| `ci.yml` → `checks` | push, PRs | **Yes** | format check, layer/leak checks |
| `ci.yml` → `linux (gcc, ubuntu-26.04)`, `linux (clang, ubuntu-26.04)`, `linux (clang, ubuntu-24.04)` | push to `main`, PRs (GCC and 24.04: [full CI](#jobs-on-pull-requests) only) | **Yes** | The supported Linux targets (#127): `ci-linux-gcc` / `ci-linux-clang` build all targets with warnings as errors and run the whole suite on Mesa llvmpipe under Xvfb with GPU tests and example smoke runs required (the step fails if a test did not run), then the platform's window tests again on Wayland (Weston's X11 backend inside Xvfb, since GLFW 3.4 crashes on a compositor without a seat), then the game template as in the Windows job. On pull requests, `linux (clang, ubuntu-26.04)` then runs clang-tidy on the changed lines ([clang-tidy on changes](#layer-and-leak-checks)). 24.04 builds with its own Clang 18 and its older standard library. **GCC needs 14.3 or newer:** GCC 13 and 14.2, the GCCs Ubuntu 24.04 packages, cannot brace-initialize a struct with a C-array member that has a default member initializer (`GraphicsPipelineDesc::colorBlend`, `RenderPassDesc::colorAttachments`), so even `createGraphicsPipeline({})` fails there (fixed in GCC 14.3). Without the initializer GCC 15 and Clang warn about the member in every designated initializer, and `std::array` would change how games write `.colorAttachments = {{.texture = ...}}`; so on 24.04 Clang is the supported compiler |
| `ci.yml` → `linux-portable` | push to `main`, [full CI](#jobs-on-pull-requests) | **Yes** | `linux-gcc-portable`: the build without a window system (`TESERRA_PORTABLE_ONLY`: core, ecs, scene, rhi + null backend, platform without its window backend), so it keeps building for tools and servers; a few minutes, without GLFW, glslang or SPIRV-Cross |
| `sanitizers.yml` → `windows-msvc-asan`, `linux-clang-asan` | push to `main`, nightly, by hand, PRs labeled `needs-asan` | No | `ci-windows-asan` and `ci-linux-asan` (#596): build, all tests ([sanitizers](#sanitizers)); on Linux also UBSan and leaks. As on Windows, the GPU and window tests skip there: no display |
| `gpu.yml` → `gpu-software` | push to `main`, PRs touching `engine/rhi`, `engine/renderer`, `tests/gpu` | Yes once introduced | GPU tests on a software rasterizer (approach decided by the headless GPU testing spike) |
| `bench.yml` | push to `main` touching core, ECS, renderer or `benchmarks/`; manual | No | The ECS, arena and sprite batcher benchmarks in Release, results as artifact |
| `api-docs.yml` → `api-docs`, `publish` | push to `main`, PRs changing public headers or `docs/api/`, by hand | No | Doxygen over the public headers (`docs/api/Doxyfile`), failing on any warning; then `tools/scripts/check_api_docs.py`, failing on a public class, member, function or macro without documentation that `docs/api/undocumented.txt` does not list (#596); on `main`, `publish` deploys the site to [GitHub Pages](https://fyernald.github.io/teserra/) (Settings → Pages → Source: GitHub Actions) |
| `coverage.yml` → `coverage` | push to `main` touching `engine/` or `tests/`, by hand, PRs changing the workflow or presets | No | `linux-clang-coverage`: build and tests of the portable modules with Clang's coverage, a table per module in the job summary and the HTML report as the `coverage` artifact ([coverage](testing-strategy.md#coverage)) |
| `release.yml` | tag `v*`; PRs that change the packaging | - | On a tag: checks it (SemVer, annotated, on `main`, green CI, matches `CMakeLists.txt`), drafts the GitHub Release with generated notes, builds Release on `windows-latest` and attaches the examples zip. On a PR: the build and the zip only, as a workflow artifact ([release process](../process/release-process.md#release-artifacts)) |

### Jobs on pull requests

A pull request runs three CI jobs: `checks`, `windows-msvc` (Debug, GPU tests, game template) and `linux (clang, ubuntu-26.04)` (GPU tests, Wayland, clang-tidy). The account runs at most 20 jobs at once, and nine jobs per push kept pull requests waiting for hours (#870).

**Full CI** adds `windows-msvc-release`, `windows-msvc-profile`, `windows-msvc-2022`, `linux (gcc, ubuntu-26.04)`, `linux (clang, ubuntu-24.04)` and `linux-portable`. It runs on every push to `main`, by hand, and on pull requests labeled `needs-full-ci`. The label counts from the next push, since a run started by labeling would cancel the one in progress; `gh workflow run ci.yml --ref <branch>` runs full CI without a push. Add the label to a change that can differ between build types or compilers: build files and presets, `vcpkg.json`, templates and type traits, component registration, code only Release or profiling builds compile. A failure of one of these jobs on `main` is fixed there first.

### Checking a batch of pull requests

Pull requests are tested on their own branch, not on `main` plus the others waiting beside them, and the required checks are not "up to date" ([branch protection](#branch-protection-manual-repository-setting)). Two pull requests that pass alone can still break each other, so a batch of them is checked together once before it is merged:

1. Make a branch from `main` that merges the pull requests' branches, and push it. A push to a branch other than `main` starts no workflow.

   ```bash
   git switch -c batch/<date> origin/main
   git merge --no-ff origin/<first-branch> origin/<second-branch> ...
   git push origin batch/<date>
   ```

2. Run full CI on it by hand: `gh workflow run ci.yml --ref batch/<date>` (or Actions → CI → Run workflow). It runs every job, the three of a pull request and the six of [full CI](#jobs-on-pull-requests), on the combined tree.
3. A merge that conflicts, a build or a test that fails now is a problem between the pull requests: fix it in one of them, push, and run again.
4. When the run is green, squash-merge the pull requests one after the other and delete the `batch/<date>` branch. Each push to `main` runs full CI again, and a failure of one of its jobs is fixed on `main` first.

The `windows-msvc` job runs on `windows-latest`: it runs `vcvars64.bat` of the newest Visual Studio on the runner (found with `vswhere`) and exports the resulting environment, uses the runner's preinstalled vcpkg as `VCPKG_ROOT`, then configures, builds and tests with the `ci-windows` preset. `windows-msvc-extra` runs the same steps with `ci-windows-release` as `windows-msvc-release`: local work builds only `windows-msvc-debug`, so full CI is where Release builds and runs its tests. A failed Catch2 check is annotated on its source line through a problem matcher (`.github/problem-matchers/catch2.json`); CTest's JUnit report (`build/ci-windows/junit.xml`) becomes the `windows-msvc tests` check run with a summary and is uploaded as an artifact. A newer push to the same branch or PR cancels the run in progress. Third-party actions are pinned to a commit SHA.

**Caching.** vcpkg's `files` binary-cache provider writes compiled packages to a directory that `actions/cache` restores before configuring and saves right after a successful configure, so a later build or test failure loses nothing, and a run that is cancelled or fails while vcpkg is still installing saves nothing: an exact key hit is never saved again, so a partial or stale cache under a key would stay there. The key is triplet + runner image version (which fixes the compiler) + hash of `vcpkg.json` and `vcpkg-configuration.json`; a key miss falls back to the newest cache of the same triplet, so a manifest change only rebuilds the packages that changed. Pull request runs restore and never save: only other runs of the same pull request could read their caches, which count against the repository's 10 GB and push out the ones of `main`. A pull request that changes the manifest therefore rebuilds the changed packages on every push. vcpkg's former GitHub Actions cache provider (`x-gha`) no longer exists, and a GitHub Packages NuGet feed would need package write permissions and NuGet setup for the same result.

**Compiler cache.** The two pull request build jobs, `windows-msvc` and `linux (clang, ubuntu-26.04)`, compile through [sccache](https://github.com/mozilla/sccache) (#874): the configure step sets it as `CMAKE_C_COMPILER_LAUNCHER` and `CMAKE_CXX_COMPILER_LAUNCHER`, and it keeps the objects in `$RUNNER_TEMP/sccache`, which `actions/cache` restores from the newest cache of the job on `main`. A push then compiles only the files its change reaches. sccache cannot cache an MSVC compile that writes into a shared PDB (`/Zi`), so the Windows job sets `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded` (`/Z7`): the debug information goes into the objects and the linker makes the same PDBs from them ([release symbols](#release-symbols) keeps a format a build chose). As with vcpkg, only `main` saves, after a build that passed, under a key with the commit; the step after it deletes the job's older compiler caches on `main`, so the cache holds one per job (sccache trims its directory to `SCCACHE_CACHE_SIZE`: 3 GB on Windows, 1 GB on Linux). The full CI jobs build without it: they run on `main`, where nobody waits for them, and their caches would not fit next to the vcpkg ones. The job log's `sccache` summary shows the hits.

### Branch protection (manual repository setting)

`main` requires: PR before merge, status checks `windows-msvc`, `checks` and `linux (clang, ubuntu-26.04)` passing, linear history (squash merge), no force pushes. The maintainer may self-merge after the checklist is satisfied.

To set it up (Settings → Branches → Add branch ruleset, or a classic branch protection rule for `main`):

1. Target branch `main`; enforcement **Active**.
2. **Require a pull request before merging** (required approvals: 0, so the maintainer can self-merge).
3. **Require status checks to pass**, without "require branches to be up to date": with it, every merge makes the other open pull requests out of date and each of them waits for CI again, which for a batch of pull requests is a queue as long as the batch (#872). Checks of the whole batch come from [one run before merging](#checking-a-batch-of-pull-requests) instead; add `windows-msvc`, `checks` and `linux (clang, ubuntu-26.04)`, the jobs every pull request runs (they appear in the list after the workflow has run once).
4. **Require linear history**; under Settings → General → Pull Requests allow only **squash merging**.
5. **Block force pushes** and **restrict deletions**.

## Profiling builds

```bash
cmake --preset profile
cmake --build --preset profile --target <example>
```

Run the example and connect the Tracy profiler whose version matches the vcpkg `tracy` port (documented in `vcpkg.json` comments when the port is added).
