# Teserra

**A modern C++20 game engine for indie developers.** 2D first, built on an architecture that is ready for 3D, Vulkan and Linux from day one.

[![CI](https://github.com/fyernald/teserra/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/fyernald/teserra/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Release: v0.3.5](https://img.shields.io/badge/release-v0.3.5-blue.svg)](https://github.com/fyernald/teserra/releases/tag/v0.3.5)
![Status: alpha](https://img.shields.io/badge/status-alpha-orange.svg)

> **Status: [v0.3.5](https://github.com/fyernald/teserra/releases/tag/v0.3.5) is out:** a far bigger Lantern Rush (an island to roam, new cards, chiefs and events, night and weather lighting), post-processing and lens effects, and pixel-art lights; since v0.3.4 particles (`ParticleEmitter`) and a bigger Lantern Rush (more weapons, enemy kinds and a boss, menus, music, effects); since v0.3.3 text rendering (sharp MSDF fonts compiled at build time, a default font, bitmap fonts for pixel art), collision at scale (layers, a grid broadphase, radius and box queries) and **Lantern Rush**, the [showcase game](examples/lantern_rush/main.cpp); since v0.3.2 an in-engine visual profiler and, since v0.3.1, multithreading with a job system and parallel ECS systems, on top of v0.3.0's API conventions (components hold their assets, `teserra::prelude` for small games) and v0.2's Linux, sound and in-game debug tools. Patch releases (0.3.1, 0.3.2, ...) follow as features land. Tell us how it went in the [feedback request](https://github.com/fyernald/teserra/issues?q=is%3Aissue+is%3Aopen+label%3Afeedback). The 2D engine works on Windows and Linux: sprites, tilemaps, scenes with an ECS, assets, input and a pixel-perfect render path, shown by a [small demo game](examples/demo_game/main.cpp). Try the examples from the release's zip, or [make a game](docs/guides/getting-started.md) with it. The API can still change before 1.0. Follow progress on the **[GitHub Project](https://github.com/users/fyernald/projects/3)**.

## Vision

Teserra aims to be an engine you can **read, understand and ship games with**:

- **Approachable for indie developers:** a small, documented C++ API: create an app, spawn entities with plain-data components, write systems as functions, run.
- **Understandable inside:** core systems (RHI, renderer, ECS, memory utilities) are written from scratch and documented with architecture docs and decision records. Boring solved problems (windowing, image decoding, logging) use well-known libraries behind engine-owned interfaces.
- **Built to grow:** v1 is a 2D engine, but transforms, cameras, materials, vertex formats and render targets are 3D-capable; the renderer sits on a Vulkan-style RHI; the platform layer keeps Windows specifics in one place.

## Feature goals

| Version | Goals |
|---|---|
| **v0.1** (first public release) | OpenGL 4.5 backend behind an explicit RHI, build-time shader pipeline (GLSL → SPIR-V), sprites with batching, 2D camera, custom ECS with scenes and systems, asset system, tilemaps (Tiled import), debug draw, a demo game, Windows x64 |
| **v0.2** (released) | Dear ImGui debug tools, Linux support, audio, an installable CMake package |
| **v0.3** (released; 0.3.x patches follow) | API conventions (ADR-0028), `teserra::prelude`; 0.3.1 multithreading with a job system; 0.3.2 a visual profiler; 0.3.3 text rendering, collision at scale and the showcase game Lantern Rush; 0.3.4 particles; 0.3.5 post-processing, lights and a far bigger Lantern Rush |
| v0.4 → v1.0 | Editor, 2D physics integration, API stabilization |
| v2.0 | Vulkan backend, 3D renderer |
| v3.0+ | Scripting |

### Supported platforms

| | Windows (since v0.1) | Linux (since v0.2) |
|---|---|---|
| Operating system | Windows 10 and 11, x64 | Ubuntu 24.04 and 26.04 LTS, x64, on X11 or Wayland; other distributions best-effort |
| GPU | Any GPU with an OpenGL 4.5 core driver | Any GPU with an OpenGL 4.5 core driver (Mesa or vendor) |
| Compiler | MSVC from Visual Studio 2022 17.8+ or 2026 | GCC 14.3+ or Clang 18+ (on Ubuntu 24.04, Clang) |

Linux support is decided in [ADR-0026](docs/adr/0026-linux-support-targets.md); CI builds and tests every supported target on each pull request.

The detailed roadmap, iterations and backlog live **only** in the [GitHub Project](https://github.com/users/fyernald/projects/3) and [issues](https://github.com/fyernald/teserra/issues).

## Quickstart

### Make a game

Copy the game template and build it, from a **Developer PowerShell for VS** (Visual Studio 2022 17.8+ or 2026 with "Desktop development with C++", and git):

```powershell
git clone --depth 1 https://github.com/fyernald/teserra.git
Copy-Item -Recurse teserra/templates/minimal_game my_game
cd my_game
cmake --workflow --preset debug
build/debug/minimal_game
```

On Linux the same steps work from a terminal once the packages are installed ([getting started](docs/guides/getting-started.md#1-install-the-tools)), with `cp -r` for the copy.

The template fetches Teserra with CMake's FetchContent, so the game is its own project. The **[getting-started guide](docs/guides/getting-started.md)** walks through it and grows it into a small game; the [examples](examples/README.md) show the rest of the engine.

A game in Teserra looks like this:

```cpp
#include <teserra/teserra.hpp>

// The prelude: App, Scene, Transform, SpriteRenderer, Key, ... without their namespaces.
using namespace teserra::prelude;

struct Player {
    f32 speed = 4.0F;
};

void movePlayer(SystemContext& ctx) {
    const auto& input = ctx.resource<const Input>();
    const Vec2 direction =
        input.axis2D(Key::A, Key::D, Key::S, Key::W);
    const f32 dt = ctx.resource<const Time>().deltaSeconds();
    for (auto [entity, transform, player] : ctx.view<Transform, const Player>()) {
        transform.setPosition2D(transform.position2D() + (direction * player.speed * dt));
    }
}

int main(int argc, char** argv) {
    App app{{.title = "My game", .windowSize = {1280, 720}, .args = {argc, argv}}};
    Scene& level = app.scenes().create("level");
    const auto heroTexture = app.assets().load<Texture>("assets://hero.png");

    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});

    const Entity hero = level.spawn();
    level.add<Transform>(hero);
    level.add<SpriteRenderer>(hero, SpriteRenderer{.texture = heroTexture});
    level.add<Player>(hero);

    level.systems()
        .add(Phase::Update, "move_player", movePlayer)
        .reads<Player>()
        .writes<Transform>()
        .readsResource<Input>()
        .readsResource<Time>();
    return app.run(level);
}
```

Design and rationale: [public API](docs/architecture/public-api.md).

### Work on the engine

**New machine?** Install [Git for Windows](https://git-scm.com), then in Git Bash:

```bash
git clone https://github.com/fyernald/teserra.git
cd teserra
bash tools/setup/setup.sh
```

It checks what the build needs (Visual Studio Build Tools with the C++ workload, CMake, Ninja, vcpkg, the Windows SDK, Python, clang-format / clang-tidy), downloads and installs what is missing with a progress bar, explains any problem with a fix, then configures, builds and runs the tests. `--check` only reports; `--help` lists the options.

**By hand:** Requirements: Windows 10/11 x64, Visual Studio 2022 17.8+ or 2026 with "Desktop development with C++" (or MSVC Build Tools + CMake 3.28 + Ninja + vcpkg), and git. From a **Developer PowerShell for VS**:

```bash
git clone https://github.com/fyernald/teserra.git
cd teserra
cmake --workflow --preset windows-msvc-debug
build/windows-msvc-debug/examples/demo_game/teserra_demo_game
```

The workflow preset configures, builds and runs the tests; the first run also builds the dependencies through vcpkg, which takes a few minutes. Every example is in `build/windows-msvc-debug/examples/<name>/`; [examples/README.md](examples/README.md) says what each one shows. Details, other presets and IDE setup: [build and CI](docs/guides/build-and-ci.md).

## Documentation

- [Getting started](docs/guides/getting-started.md) · [Examples](examples/README.md)
- [Documentation index](docs/README.md) · [API reference](https://fyernald.github.io/teserra/) (from the public headers)
- [Architecture overview](docs/architecture/overview.md) · [RHI](docs/architecture/rhi.md) · [Renderer](docs/architecture/renderer.md) · [ECS](docs/architecture/ecs.md)
- [Architecture Decision Records](docs/adr/README.md)
- [Development process](docs/process/development-process.md)

## Contributing

Contributions, testing and feedback are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow and how to pick issues from the Project, and follow the [Code of Conduct](CODE_OF_CONDUCT.md). Security issues: see [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE). Rationale in [ADR-0018](docs/adr/0018-license-mit.md).
