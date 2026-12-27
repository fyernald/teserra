# Architecture overview

Teserra is a layered C++20 engine. v1 ships a 2D engine; every layer is designed so that 3D rendering, a Vulkan backend and a Linux port are **additions**, not rewrites.

This page is the map. Each layer has its own document:
[RHI](rhi.md) · [renderer](renderer.md) · [game UI](ui.md) · [platform](platform-abstraction.md) · [ECS](ecs.md) · [assets](assets.md) · [audio](audio.md) · [physics](physics.md) · [memory and performance](memory-and-performance.md) · [editor](editor.md) · [editor and scripting (future)](editor-and-scripting-future.md).

## Design goals

1. **Understandable.** A contributor can read one module without reading the ones above it.
2. **Strict dependency direction.** Lower layers never know about upper layers. No exceptions, no "just this once" includes.
3. **Backend and platform neutrality above the line.** Nothing above `rhi`/`platform` sees OpenGL, GLFW or Win32 types.
4. **Explicit over implicit.** Services are passed as parameters or reachable from an explicit context object; no hidden singletons.
5. **Simple and correct first, fast second, measured always.**

Non-goals for v1: multithreaded rendering, 3D rendering, Vulkan, Linux/macOS support, scripting, an editor, audio (v0.2 adds it, [audio](audio.md)). Each has a documented future path.

## Layers

```mermaid
flowchart BT
    core["<b>core</b> (L0)<br/>types, assert, log, Result,<br/>handles, math, memory, profile"]
    platform["<b>platform</b> (L1)<br/>Platform, Window, Input,<br/>FileSystem, Clock, DynamicLibrary"]
    rhi["<b>rhi</b> (L2)<br/>Device, CommandList, Pipeline,<br/>Buffer, Texture, BindGroup"]
    assets["<b>assets</b> (L2)<br/>AssetId, AssetRegistry,<br/>loaders, ImageData"]
    renderer["<b>renderer</b> (L3)<br/>frames, passes, cameras,<br/>sprite batcher, materials"]
    audio["<b>audio</b> (L3)<br/>AudioEngine, clips,<br/>voices (miniaudio)"]
    ecs["<b>ecs</b> (L4)<br/>World, Entity, pools,<br/>views, events"]
    physics["<b>physics</b> (L4)<br/>World2D, bodies, shapes<br/>(Box2D)"]
    scene["<b>scene</b> (L5)<br/>Scene, Transform, systems,<br/>render extraction, tilemaps"]
    engine["<b>engine</b> (L6)<br/>App, main loop, services"]
    editor["<b>editor</b> (L8)<br/>documents, undo, edits,<br/>the editor's window"]

    platform --> core
    rhi --> platform
    assets --> platform
    renderer --> rhi
    renderer --> assets
    audio --> assets
    ecs --> core
    physics --> core
    scene --> ecs
    scene --> renderer
    scene --> physics
    engine --> scene
    editor --> engine
```

Arrows point from a module to what it depends on. A module may depend on any module in a **strictly lower** layer; same-layer and upward dependencies are forbidden.

| Layer | Module (CMake target) | Responsibility | May depend on | Third-party (visibility) |
|---|---|---|---|---|
| 0 | `teserra_core` | Fundamental types, assertions, logging facade, `Result`, generational handles, math aliases, allocators, profiling macros | - | glm (PUBLIC), tl-expected (PUBLIC), spdlog (PRIVATE), Tracy (PRIVATE, optional) |
| 1 | `teserra_platform` | OS and windowing services behind interfaces | core | GLFW (PRIVATE) |
| 2 | `teserra_rhi` | Backend-agnostic GPU interface, command recording, validation | core, platform | - |
| 2 | `teserra_assets` | Asset IDs, handles, registry, loader interfaces, CPU-side decoding | core, platform | stb_image (PRIVATE) |
| 3 | `teserra_rhi_opengl` | OpenGL 4.5 backend (separate target, linked by `engine`) | core, platform, rhi | glad (vendored as `teserra_glad`, PRIVATE) |
| 3 | `teserra_rhi_null` | Recording/validating backend for headless tests and runs; always built | core, platform, rhi | - |
| 3 | `teserra_audio` | Sound: clips, voices mixed into the sound device or offline ([ADR-0027](../adr/0027-audio-miniaudio.md), [audio](audio.md)) | core, assets | miniaudio (PRIVATE) |
| 3 | `teserra_renderer` | Frame structure, render passes, cameras, materials, sprite batching, debug draw | rhi, assets | - |
| 4 | `teserra_ecs` | Entities, component storage, views, events, deferred commands | core | - |
| 4 | `teserra_physics` | 2D rigid bodies: a world of bodies and shapes, stepped by its caller ([ADR-0033](../adr/0033-2d-physics-library.md), [physics](physics.md)) | core | Box2D (PRIVATE) |
| 5 | `teserra_scene` | Scenes owning worlds, transforms, system scheduling, ECS-to-renderer extraction, tilemaps, rigid bodies as components | ecs, physics, renderer, assets | - |
| 6 | `teserra_debug_ui` | The in-game debug tools: a Dear ImGui context and its renderer backend on the RHI, drawn as an overlay pass of the renderer ([ADR-0013](../adr/0013-dear-imgui-debug-ui-and-editor.md)); only with `TESERRA_WITH_DEBUG_UI` | scene, renderer, assets, audio, platform | Dear ImGui (PUBLIC: games write their own debug windows) |
| 7 | `teserra_engine` | `App`, main loop, wiring of services, backend selection, umbrella header `<teserra/teserra.hpp>` | scene, debug_ui, rhi backends | - |
| 8 | `teserra_editor` | The editor as a library: documents of scenes with undo and redo, and the edits every editor offers ([ADR-0050](../adr/0050-editor-documents-and-undo.md), [editor](editor.md)), and its window of docked panels, drawn with the engine's UI ([ADR-0051](../adr/0051-editor-on-the-engine-ui.md)); a game builds its own editor on it | engine, scene, assets | - |

Notes:

- `ecs` depends only on `core`. It sits above `renderer` so that **the renderer can never depend on the ECS**. The renderer consumes plain render data; `scene` extracts that data from the ECS.
- `assets` is a sibling of `rhi`: it knows files and CPU-side data, not GPU objects. GPU-resident asset types (textures, shaders) are created by loaders that the **renderer** registers with the asset registry.
- Backends (`teserra_rhi_opengl`, `teserra_rhi_null`, later `teserra_rhi_vulkan`) are linked only by `teserra_engine` and tests. The renderer links only the abstract `teserra_rhi`. Backends are in layer 3 because they depend on `rhi` (layer 2); nothing depends on them except `engine` and tests.

## How the layering is enforced

Rules that rely on discipline erode. Teserra enforces layering mechanically at three points:

1. **CMake configure time.** Every module is declared with

   ```cmake
   teserra_add_module(renderer LAYER 3 DEPENDS rhi assets)
   ```

   The helper (in `cmake/TeserraModule.cmake`) creates `teserra_renderer` + alias `Teserra::Renderer`, sets include directories, links `DEPENDS` as `PUBLIC` engine dependencies, and **fails configuration** if any dependency has a layer number ≥ the module's own. Third-party libraries are linked separately with `teserra_link_third_party(<module> PRIVATE spdlog::spdlog)`, which makes visibility a reviewed, explicit choice.
2. **Include check (CI).** `tools/scripts/check_layers.py` scans `#include <teserra/<module>/...>` in each module and fails if a module includes headers of a module it does not depend on. This catches include-path leakage through transitive `PUBLIC` dependencies.
3. **Leak checks (CI).** `tools/scripts/check_gl_leaks.py` fails if GL identifiers (`GL_*`, `gl[A-Z][a-z]*`, `GLuint`, `<glad/`) appear outside `engine/rhi/backends/opengl/` (Vulkan ones outside `engine/rhi/backends/vulkan/`), if GLFW names or headers appear outside `engine/platform/src/glfw/`, if Win32 headers appear outside Windows-only files of `engine/platform/`, and if miniaudio names appear outside `engine/audio/src/`. `glm::` outside `engine/core/` is flagged by the same script ([ADR-0008](../adr/0008-glm-math-behind-aliases.md)). The exact rules are in [build-and-ci](../guides/build-and-ci.md#layer-and-leak-checks).

## Runtime structure

```mermaid
flowchart TD
    App["engine::App"] --> Platform["platform::Platform"]
    App --> Window["platform::Window"]
    App --> Input["platform::Input"]
    App --> Device["rhi::Device (OpenGL backend)"]
    App --> Assets["assets::AssetRegistry"]
    App --> Audio["audio::AudioEngine"]
    App --> Renderer["renderer::Renderer"]
    App --> Scenes["scene::SceneManager"]
    Scenes --> Scene["scene::Scene"]
    Scene --> World["ecs::World"]
    Scene --> Scheduler["scene::SystemScheduler"]
    Renderer -. uses .-> Device
    Renderer -. registers loaders .-> Assets
```

- `App` owns all services by value or `std::unique_ptr` and passes them **by reference** to whoever needs them. Construction order is the dependency order; destruction is reverse (RAII).
- Gameplay systems reach services through a `SystemContext` (world, time, input, assets, renderer-facing debug draw), never through globals.
- There is **no engine singleton**. Tests can create several `World`s, a null `Device`, or a headless `Platform` side by side.

## Frame flow (v1)

```mermaid
sequenceDiagram
    participant App
    participant Platform
    participant Scene
    participant Renderer
    participant Device as rhi::Device
    App->>Platform: pollEvents() → Input updated (debug UI input filtered out)
    App->>App: debug UI frame begins (if open)
    loop fixed steps (accumulator)
        App->>Scene: run FixedUpdate systems
    end
    App->>Scene: run Update / PostUpdate systems
    App->>Scene: extract render data (sprites, tilemaps, cameras)
    App->>App: debug UI windows drawn, its frame ends (if open)
    App->>Renderer: beginFrame() (waits for frame slot fence)
    Renderer->>Device: record passes into CommandList(s), then the debug UI over them
    Renderer->>Device: submit + present
    App->>Scene: flush deferred commands, clear frame events
```

- **Single-threaded in v1.** Everything runs on the main thread. Data structures are designed so that render extraction and command recording can move to worker threads later (command lists do not touch backend state while recording; systems declare data access).
- Fixed-timestep simulation (`FixedUpdate`, default 60 Hz) with variable-rate rendering. Interpolation of transforms is a future option.

## Cross-cutting policies

| Topic | Policy | Source of truth |
|---|---|---|
| Errors | Assertions for bugs, `Result<T>` for recoverable errors, `TESERRA_FATAL` for unrecoverable; engine code never throws | [ADR-0016](../adr/0016-error-handling-policy.md) |
| Logging | `TESERRA_LOG_*` facade, categories, compile-time floor | [ADR-0011](../adr/0011-logging-spdlog-facade.md) |
| Profiling | `TESERRA_PROFILE_*` macros, Tracy when enabled | [ADR-0023](../adr/0023-profiling-tracy.md) |
| Handles | Generational handles for all runtime resources | [ADR-0020](../adr/0020-generational-handles.md) |
| Conventions | Right-handed Y-up, depth `[0, 1]`, top-left texture origin | [ADR-0024](../adr/0024-coordinate-conventions.md) |
| Memory | No per-frame heap allocations in hot paths after warm-up | [memory and performance](memory-and-performance.md) |
| Patterns | Only patterns from the catalog; deviations need an ADR/RFC | [patterns and conventions](../guides/patterns-and-conventions.md) |

## Console

`<teserra/core/console.hpp>` (#623, part of #611). A `Console` is a registry of commands and variables, and the parser that runs text lines on it; it has no window and no global state. The debug UI's console window, the App's engine variables and the `--set` flag are in #624, below.

- **Commands.** `addCommand(name, help, function)` takes any callable whose parameters are `i32`, `u32`, `f32`, `bool`, `std::string` or `std::string_view`: the words of the line are parsed to those types, and a wrong count or a word that does not parse gives `usage: give <int>` and calls nothing. The function returns void, a `std::string` (the output) or a `ConsoleResult`.
- **Variables.** `addVariable(name, help, value&, ...)` binds a game's own `bool`, `std::string`, or `i32` and `f32` with a range; the console never owns the value. `name` prints it, `name value` or `set name value` changes it (a number is clamped to its range), and `get name` prints it. A read-only variable cannot be set.
- **Lines and scripts.** Words are split at spaces; double quotes keep spaces in a word (`\"` and `\` inside them), and `#` and `//` start a comment. `executeScript(text)` runs every line, goes on after a failure, and reports the failed ones with their line number: the form of a config file.
- **Cheats.** A command or variable flagged `{.cheat = true}` is refused, and left out of completion, until `setCheatsEnabled(true)`, which the game turns on in development builds only.
- **In the App** (#624). `App::console()` is the App's console: a game adds its commands and variables before `run()`, and the engine has `quit`, `seed` and variables for its settings: `time.scale` (the active scene's game speed, 0 to 4, applied when it changes), `render.vsync` (the swapchain's present mode, switched at run time), `render.lighting` (the active scene's `AmbientLight::enabled`, applied when it changes: `--set render.lighting=off` draws a run without its lights, for before and after numbers), `render.post` (#611: off leaves the active scene's bloom, color grade, vignette, chromatic aberration and distortion out of the frame through `RenderExtraction::postEffects`, while fades and color vision stay and the scene's `PostProcess` keeps its values), `jobs.threads` (#611: `App::jobs()`' worker threads, 0 up to the hardware threads, applied between frames) and, with the engine profiler, `debug.profiler` (#611: whether it records). A change in the Jobs window or the Profiler window's Record box shows in its variable, and whichever side changed last wins. `AppConfig::cheats` (on in debug builds, off in release ones) is what `setCheatsEnabled()` gets, so cheat commands are refused in a shipped game unless it opts in. `--set name=value` on the command line (any number of them) runs on the console before the first frame, so benchmarks and CI use the same variables as a player does; a failed one is logged as a warning.
- **Files** (#677). `AppConfig::autoexecFile` (such as `assets://autoexec.cfg`) is a script the console runs before the first frame, and the `exec <path>` command runs any file of the mounts the same way (a line that fails is reported with its number, a script that runs itself stops at eight levels). `AppConfig::consoleConfigFile` (such as `user://console.cfg`) keeps the variables flagged `{.saved = true}`: `Console::savedVariablesScript()` writes them as `name "value"` lines when `run()` ends, and the file is run at the next start. The order is autoexec, the saved file, then the `--set` flags, so the command line wins. A missing file is the first run and is skipped; a game with no saved variable leaves the file alone. `access.shake`, `access.flash` and `access.lens` are flagged saved; the display settings file keeps vsync (#615) so no value is in two files. `Console::undocumented()` lists what has no help text, and a test keeps the App's console documented.
- **The window** (`<teserra/debug_ui/console_window.hpp>`). With the debug UI, the **Console** window has the scrollback (a refused line in red) and an input line: Enter runs the line (the echo, then the output), the up and down keys walk the last hundred lines (`ConsoleHistory`, which gives back the line being typed after the newest), and Tab completes the name at the start of the line (`completeConsoleInput()`: one match gets a space, several are listed and the line takes what they share). The log is in the same scrollback (#611): `followLog(buffer)` takes the messages of a `LogBuffer` (`LogConsole::buffer()`; the App's Console window follows its Log window's) between the commands, as `level [category] message` lines colored by level, Info and above unless `logFilter()` says otherwise. New log lines keep the scrollback at the newest one unless the player scrolled up; a line they run always scrolls down to it. The **Log** window stays for its filters and times.
- **Completion.** `complete(prefix)` lists the names that start with the prefix, and `commonPrefix()` is what Tab completes to. The built-in commands are `help`, `list`, `set` and `get`.
- **Completing arguments** (#727). Once the line has a space, Tab completes the word being typed to the values the console knows for that argument: `completeArguments(words)` gives the variable names for `help`, `get` and the first argument of `set`, `true`, `false`, `on` and `off` for a boolean variable (and for the second argument of `set` on one), and whatever a game gave with `setArgumentValues(name, index, values)`, such as `console.setArgumentValues("spawn", 0, {"goblin", "bat"})`. Cheats stay out until they are enabled. In the window, one match completes the word and adds a space, several share their prefix and are listed, and a word the console knows nothing for stays as typed.

## v1 vs future

| Area | v1 (v0.1 release) | Future |
|---|---|---|
| Rendering | 2D: sprites, tilemaps, cameras (ortho), debug draw, offscreen targets | 3D renderer, render graph, lighting, post-processing (v2) |
| Backends | OpenGL 4.5, null | Vulkan (v2), possibly Metal/D3D12 |
| Platforms | Windows (supported), Linux (core modules built in CI) | Linux supported (v0.2), others later |
| Threading | Single-threaded | Job system, parallel systems, render thread |
| Tools | Examples, Tracy | ImGui debug tools (v0.2), editor (v0.3+), asset cooker |
| Gameplay | C++ | Scripting (v3-v4) |
