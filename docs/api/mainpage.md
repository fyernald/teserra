# Teserra API reference

The public headers of Teserra's modules, generated from their `///` comments. Each module is a CMake target (`Teserra::Core`, `Teserra::Ecs`, ...); a game usually links `Teserra::Engine` and includes `<teserra/teserra.hpp>`.

| Module | Headers | What it is |
|---|---|---|
| core | `<teserra/core/...>` | Types, results and errors, logging, asserts, math, handles, the job system, the profiler |
| platform | `<teserra/platform/...>` | Windows, input, files, time, OpenGL contexts |
| rhi | `<teserra/rhi/...>` | The rendering hardware interface: devices, buffers, textures, pipelines, command lists |
| rhi_null, rhi_opengl | `<teserra/rhi_null/...>`, `<teserra/rhi_opengl/...>` | The headless and OpenGL 4.5 backends |
| renderer | `<teserra/renderer/...>` | Cameras, sprite batching, materials, fonts and text, render targets, post-processing |
| assets | `<teserra/assets/...>` | The asset registry, mounts, images, JSON and Tiled maps |
| audio | `<teserra/audio/...>` | Audio clips and the audio engine |
| ecs | `<teserra/ecs/...>` | The world, components, views, systems and schedules |
| physics | `<teserra/physics/...>` | 2D rigid bodies: worlds, bodies, shapes |
| scene | `<teserra/scene/...>` | Scenes, transforms, tilemaps, collision, lights, particles, animation, tweens, crowds, UI |
| debug_ui | `<teserra/debug_ui/...>` | Dear ImGui windows: inspector, profiler, log console |
| engine | `<teserra/engine/...>`, `<teserra/teserra.hpp>` | The `App` that ties them together, and the one include for games |

The design behind each module is in the [architecture documents](https://github.com/fyernald/teserra/tree/main/docs/architecture), and how to start a game in the [README](https://github.com/fyernald/teserra#readme).
