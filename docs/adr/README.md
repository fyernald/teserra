# Architecture Decision Records

An ADR records one significant decision: the context, what we chose, what we rejected, and what it costs us. ADRs are **immutable once accepted**. To change a decision, write a new ADR that supersedes the old one and update the old one's status line only.

## When an ADR is required

- Adding, replacing or removing a third-party dependency.
- Changing a layer boundary or the allowed dependency direction ([architecture overview](../architecture/overview.md)).
- Changing a public RHI, ECS or asset interface in a way that affects backends or users.
- Deviating from the [pattern catalog](../guides/patterns-and-conventions.md).
- Anything that would surprise a contributor who read the existing docs.

Small, reversible decisions belong in the issue's design note instead. A larger proposal that needs discussion first starts as an **RFC issue** (template: *RFC*) and becomes an ADR when accepted.

## Process

1. Copy [`0000-template.md`](0000-template.md) to `NNNN-short-title.md` (next free number).
2. Status `Proposed`. Open a PR linked to the RFC or design issue.
3. When merged, status becomes `Accepted`. Superseded ADRs get `Superseded by ADR-NNNN`.

## Index

| ADR | Title | Status |
|---|---|---|
| [0001](0001-record-architecture-decisions.md) | Record architecture decisions | Accepted |
| [0002](0002-cpp20-language-standard.md) | C++20 as the language standard | Accepted |
| [0003](0003-cmake-and-vcpkg-manifest-mode.md) | CMake with vcpkg manifest mode | Accepted |
| [0004](0004-opengl-45-dsa-first-backend.md) | OpenGL 4.5 core with DSA as the first graphics backend | Accepted |
| [0005](0005-explicit-rhi-design.md) | Explicit RHI modeled on Vulkan/D3D12/Metal | Accepted |
| [0006](0006-glfw-behind-engine-interfaces.md) | GLFW behind engine-owned Window and Input interfaces | Accepted |
| [0007](0007-custom-ecs.md) | Custom ECS written from scratch | Accepted |
| [0008](0008-glm-math-behind-aliases.md) | glm for math, behind engine aliases | Accepted |
| [0009](0009-glad-gl-loader.md) | glad as the OpenGL loader | Accepted |
| [0010](0010-stb-image-decoding.md) | stb_image for image decoding | Accepted |
| [0011](0011-logging-spdlog-facade.md) | Logging through an engine facade over spdlog | Accepted |
| [0012](0012-testing-framework-catch2.md) | Catch2 v3 as the test and micro-benchmark framework | Accepted |
| [0013](0013-dear-imgui-debug-ui-and-editor.md) | Dear ImGui for debug UI and the future editor | Replaced by 0051 |
| [0014](0014-scripting-deferred.md) | Scripting deferred to v3-v4 | Accepted |
| [0015](0015-windows-first-platform-abstraction.md) | Windows first, behind a platform abstraction layer | Accepted |
| [0016](0016-error-handling-policy.md) | Error handling: results, assertions, no exceptions in engine code | Accepted |
| [0017](0017-shader-pipeline.md) | Shader pipeline: GLSL 450 to SPIR-V, SPIRV-Cross for OpenGL | Accepted |
| [0018](0018-license-mit.md) | License: MIT | Accepted |
| [0019](0019-ecs-storage-sparse-sets.md) | ECS storage model: sparse sets | Accepted (benchmark validation pending) |
| [0020](0020-generational-handles.md) | Generational handles for engine resources | Accepted |
| [0021](0021-naming-conventions.md) | Naming conventions | Accepted |
| [0022](0022-iteration-and-process-model.md) | Two-week iterations with one headline feature | Accepted |
| [0023](0023-profiling-tracy.md) | Profiling through Tracy behind engine macros | Accepted |
| [0024](0024-coordinate-conventions.md) | Coordinate system and clip-space conventions | Accepted |
| [0025](0025-json-yyjson.md) | yyjson for JSON parsing, behind an engine JSON view | Accepted |
| [0026](0026-linux-support-targets.md) | Linux support targets: Ubuntu 24.04 and 26.04 LTS, GCC 14.3+ or Clang 18+, X11 and Wayland | Accepted |
| [0027](0027-audio-miniaudio.md) | Audio with miniaudio, decoded or streamed clips | Accepted |
| [0028](0028-public-api-conventions-v0-3.md) | Public API conventions from the v0.2 review | Accepted |
| [0029](0029-job-system.md) | A job system with one mutex-guarded queue and bounded spinning | Accepted |
| [0030](0030-engine-profiler.md) | An engine profiler behind the existing profile macros, next to Tracy | Accepted |
| [0031](0031-text-msdf-fonts.md) | Text with MSDF glyph atlases, generated at build time | Accepted |
| [0032](0032-game-ui.md) | Game UI as entities, anchored rects in a UI view after the scene | Accepted |
| [0033](0033-2d-physics-library.md) | 2D physics on Box2D v3, behind engine-owned components | Accepted |
| [0034](0034-scene-file-format.md) | Scenes and prefabs as versioned JSON with stable entity ids | Accepted |
| [0035](0035-pack-files-and-mods.md) | Assets shipped in own pack files, with mods as an opt-in folder | Accepted |
| [0036](0036-tile-terrains-and-shapes.md) | Terrains from Tiled Wang sets, and tile shapes in the tile sweep | Accepted |
| [0037](0037-flash-rate-limit.md) | A fixed flash-rate limit for the engine's full-screen effects | Accepted |
| [0038](0038-skeletal-animation-gltf.md) | 2D skeletal animation imported from glTF 2.0, skinned on the CPU | Accepted |
| [0039](0039-own-file-extensions.md) | Own file extensions for the engine's file formats, JSON inside | Accepted |
| [0040](0040-streaming-music-from-disk.md) | Streaming music from disk, on a thread of the audio engine | Accepted |
| [0041](0041-tilemap-orientations.md) | Isometric, staggered and hexagonal tilemaps in one grid description | Accepted |
| [0042](0042-navigation-meshes.md) | Navigation meshes of convex polygons, with the agent's radius applied when the mesh is built | Accepted |
| [0043](0043-gpu-particle-simulation.md) | GPU particles on RHI compute pipelines, the CPU path as the default and fallback | Accepted |
| [0044](0044-ui-themes.md) | UI themes, a style asset that widgets are given by class name | Accepted |
| [0045](0045-rich-text.md) | Rich text, a bracket markup parsed into runs that the layout and the extraction share | Accepted |
| [0046](0046-platform-services.md) | Platform services behind one interface, with Steam loaded at run time | Accepted |
| [0047](0047-2d-light-shadows.md) | 2D light shadows as visibility polygons built on the CPU at extraction | Accepted |
| [0048](0048-normal-mapped-sprites.md) | Normal-mapped sprites through a normal buffer that the lights read | Accepted |
| [0049](0049-texture-atlases.md) | Texture atlases packed by the engine when an atlas file loads | Accepted |
| [0050](0050-editor-documents-and-undo.md) | Editor documents, undo by entity snapshots, and editors that games build | Accepted |
| [0051](0051-editor-on-the-engine-ui.md) | The editor and the debug tools are built with the engine's own UI, and Dear ImGui leaves the engine | Proposed |
| [0052](0052-tileset-files.md) | Tileset files, and tilesets that hold their terrains | Proposed |
| [0053](0053-edits-of-files-in-the-history.md) | The editor's edits of project files are steps of the document's history | Proposed |
| [0054](0054-projects-and-the-player.md) | Project files, a player program, and exports made by the editor | Proposed |
