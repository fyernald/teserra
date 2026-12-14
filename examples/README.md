# Examples

Each folder is one runnable program, built with the engine when Teserra is the top-level project (`TESERRA_BUILD_EXAMPLES`, on by default). After `cmake --workflow --preset windows-msvc-debug`, an example is at `build/windows-msvc-debug/examples/<name>/teserra_<name>.exe`. Every program with a window quits on Escape, opens the debug UI with the backtick key (`` ` ``, or `--debug-ui`), and runs as a CTest smoke test with `--frames N --hidden-window`, also with the debug UI open ([testing strategy](../docs/guides/testing-strategy.md#example-smoke-runs)).

To start a game of your own, use the [game template](../templates/minimal_game/README.md) and the [getting-started guide](../docs/guides/getting-started.md) instead: the examples live inside the engine's build.

## Games and scenes

The public API a game uses: the App, scenes, components, systems and assets.

| Example | What it shows | Engine parts |
|---|---|---|
| [`lantern_rush`](lantern_rush/main.cpp) | **The showcase game**, an original survivors-like: shades pour out of the dark toward the lantern bearer, whose lantern fires at the nearest one on its own; banished shades drop XP sparks, and every level deals three upgrade cards by rarity, among them orbiting embers and a light pulse. Every upgrade has a maximum level. Swift wisps join after 25 seconds, brutes after 40, and a Shade Lord with a health bar comes every 90 seconds; the numbers are in [`balance.hpp`](lantern_rush/balance.hpp). Title, pause, settings and game-over menus; it plays with the mouse, the keyboard or a gamepad alone. `--autoplay` runs a demo with every weapon; `--stress N` keeps N shades alive and logs the frame time | Collision layers and the grid broadphase's radius queries (aim, hits, pickups, crowd spacing), commands spawning and destroying hundreds of entities a second, the UI layer and widgets (HUD, cards, menus), tweens, hit-stop, camera shake and sprite flashes, `Text` damage numbers, a hierarchy (the lantern's glow on the bearer, enemies' health bars), additive sprites, `SpriteAnimation`s playing clip files (the bearer walks, flinches and falls in four directions, monsters idle, coins spin), `ParticleEmitter`s (a pool of smoke puffs for banished shades, a flare for the Shade Lord, ember trails), a tilemap, art and sounds as files hot reloaded in debug builds ([README](lantern_rush/README.md)). Uses only the public API |
| [`demo_game`](demo_game/main.cpp) | A small top-down game: collect the coins, avoid spikes and slimes, reach the door. Menu, level and win screen are scenes; Enter (or A on a gamepad) starts, F1 shows the colliders, M mutes the music; it plays with a gamepad too | Scenes and switching, components and systems, collisions with events, tilemap, render target at 320x180, art, font and sounds made in code (effects from systems, the tune as an `AudioSource` on the Music bus). Uses only the public API (checked at configure time) |
| [`particles`](particles/main.cpp) | An additive fountain arcing under gravity, alpha-blended smoke growing and fading in a light wind, a torch circling with trailing flames (T: flames in its own space instead), sparks bursting where you click, and the count of live particles | `ParticleEmitter`: rate and `burst()`, lifetime, speed and cone, spawn area, gravity, drag, size and color over life, additive and alpha blending, world and local space. Uses only the public API |
| [`localization`](localization/main.cpp) | A title, a greeting with a name, a plural line and a hint in English, French and German; 1, 2 and 3 switch the language while it runs and Up and Down change the count, so the plural forms show; German lacks one line, which shows in English and is logged once | Localization: `AppConfig::languageFiles`, JSON tables with plurals and placeholders, `LocalizedText` following `App::localizer()`, the fallback language |
| [`dialogue`](dialogue/main.cpp) | An elder's conversation from a JSON file: lines typed out, a choice picked with 1 to 3, a flag and a visit count saved through `user://` so the elder greets a returning traveler; Space continues, R starts again, the grave accent key opens the Dialogue window | Dialogue: `DialogueDef`, `DialogueRunner`, `TypedText` (`confirm()` skips, then moves on), `Variables`, `saveVariables()` and `loadVariables()`, `debugui::DialogueWindow` |
| [`transitions`](transitions/main.cpp) | Two scenes, Day and Night; Space fades to black, switches scenes while the screen is covered and fades back in, W does it through white | Scene changes with a fade: `App::transitionTo()`, `SceneTransition`, `PostProcess::fade` |
| [`text`](text/main.cpp) | Lines of text at sizes from 0.15 to 1.2 units per em, a centered title, a wrapped and centered paragraph with accents, a frame-time counter, under a zooming camera; Space pauses the zoom, O outlines the text | Text: `Text` components with the embedded default font (MSDF, sharp at any zoom), alignment, wrap, pivot, a text changed every frame, `Font::setOutline()`. Uses only the public API |
| [`sound`](sound/main.cpp) | A blip from a WAV file on Space (arrows: pan and pitch), a tune streamed from an OGG file (T, 1 and 2 for the music volume), a buzz circling the listener (B), M mutes everything | Audio: clip assets decoded or streamed (`tune.ogg.asset.json`), voices, buses, spatial voices, `--no-audio` |
| [`pixel_perfect`](pixel_perfect/main.cpp) | A pixel-art scene at 320x180, scaled by whole factors and letterboxed. A camera parented to the hero, a minimap from a second camera. F1 debug draw, F2 native resolution | Scene render target, nearest filtering, hierarchy, render-to-texture, debug draw, `Texture::create()` |
| [`tilemap`](tilemap/main.cpp) | A 256x256 map with three layers that scrolls and zooms, with an island made in Tiled at the origin; Space plants flowers, which rebuilds one chunk. F1 shows the chunks | Tilemaps and tilesets, chunk meshes and culling, debug draw, a tileset PNG in `assets/`. **The Tiled sample:** `assets/island.tmj` and its tileset `island.tsj`, loaded as a `TiledMap` and turned into a `Tilemap` and `Tileset` (`<teserra/scene/tiled.hpp>`) |
| [`platformer`](platformer/main.cpp) | A side-scrolling level: a round hero runs and jumps over hills, pits and floating planks and collects coins, under four layers of background (a sky that stays on the screen, mountains, hills and pines) that scroll by a fraction of the camera and repeat for ever. A..D or the arrows run, Space jumps (hold for higher), Z and X zoom in whole pixel steps, F (or touching the flag) blends the camera to a close-up of the flag and back, R restarts. `--autoplay` runs the hero by itself | `ParallaxLayer` with `repeat` and a factor of 0, `CameraFollow` with a dead zone and look-ahead, `CameraLimits`, `CameraZoom` with `wholePixels`, `CameraBlend` between two shots, tilemap collision with `moveInTilemap()`, a render target at 320x180, art drawn in code. Uses only the public API |
| [`scene_sprites`](scene_sprites/main.cpp) | A hero moving over grass with bobbing coins; the camera follows | Scenes, entities, components, systems with declared access and ordering, a sprite sheet in `assets/` |

## Renderer and RHI

Lower layers, for engine work and for checking hardware.

| Example | What it shows | Engine parts |
|---|---|---|
| [`perf_baseline`](perf_baseline/main.cpp) | One reference scene (sprites, bouncing colliders, a particle fountain, a panned tilemap, UI widgets, lights, all of them combined, or nothing) for as long as it takes to time its frames; the last line it prints is `PERF {...}`. Vsync off | The frame-time baseline of #581 and `tools/scripts/run_perf_baseline.py`; `--scene`, `--count`, `--measure`, `--warmup` |
| [`sprite_stress`](sprite_stress/main.cpp) | Thousands of moving sprites with 16 textures; 1 and 2 switch between 1000 and 10 000; pan, zoom, FPS in the title. Vsync off | Renderer sprite pass and batching, 2D camera, `--sprites N` |
| [`textured_quad`](textured_quad/main.cpp) | A PNG on a quad; Space switches nearest and linear filtering | RHI textures, samplers and bind groups, image decoding, embedded shaders |
| [`rhi_triangle`](rhi_triangle/main.cpp) | A turning, vertex-colored triangle | RHI buffers, shader modules, graphics pipeline, per-frame uniform buffer, `teserra_add_shaders()` |
| [`rhi_clear`](rhi_clear/main.cpp) | A window whose color cycles | The smallest RHI frame: one render pass that clears, then present |
| [`window_input`](window_input/main.cpp) | An empty window; keys, buttons, typed text and gamepad buttons go to the log, FPS, a position moved with WASD or the left stick, and the gamepad's sticks and triggers to the title | Platform: window, events, `Input`, frame timing, without the renderer |

## Console programs

| Example | What it shows | Engine parts |
|---|---|---|
| [`hello`](hello/main.cpp) | Prints the engine version | The smallest program that links Teserra |
| [`core_sandbox`](core_sandbox/main.cpp) | Logging in several categories, a recoverable error, handles, math; `--assert` fails an assertion | Core: log, `Result`, `Handle`/`HandlePool`, math, assertions |
| [`ecs_sandbox`](ecs_sandbox/main.cpp) | 100 000 entities moved through views, with a timing for each step; `--entities N` | ECS storage and views. Build Release for meaningful numbers |

## Release package

The windowed examples above are also in each release's `teserra-<version>-windows-x64-examples.zip`, ready to run without building ([release process](../docs/process/release-process.md#release-artifacts)).
