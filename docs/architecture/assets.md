# Asset system

The asset system (`teserra_assets`, layer 2) identifies, loads, caches and releases assets. It knows files and CPU-side data; GPU-resident asset types are produced by loaders that the **renderer** registers. v1 keeps the system deliberately small.

Related: [ADR-0010 stb_image](../adr/0010-stb-image-decoding.md), [ADR-0020 handles](../adr/0020-generational-handles.md), [renderer](renderer.md#materials-shaders-and-uniforms), [platform](platform-abstraction.md).

## Scope

| v1 (v0.1) | Future |
|---|---|
| `AssetId` from virtual paths, typed handles with reference counting | Stable GUIDs in sidecar `.meta` files (editor renames) |
| Synchronous loading on the main thread; loading in the background with load states ([below](#background-loading)) | Uploading large textures in parts, over several frames |
| Loader registry by asset type and file extension | Dependency graph (material → textures) with batched loading |
| Virtual mount points (`assets://`, `engine://`) | Packed archives for shipping, mod mount points |
| Fallback assets for missing/failed loads; hot reload of edited files (v0.3, [below](#hot-reload)) | Directory-wide change notifications for the editor (new and renamed files) |
| Asset types: `ImageData` (CPU), `Texture`, `Shader`, `Material`, `SpriteSheet`, `Tileset`, `TilemapData`; `AudioClip` (v0.2); `AnimationClip` (v0.3) | Meshes, fonts, prefabs |
| Source formats loaded directly (PNG, `.tshader`, Tiled `.tmj` JSON) | Offline importer/cooker to runtime formats (KTX2/BasisU textures, binary maps) |

## Handles and IDs

```cpp
// Stable identity: 64-bit hash of the normalized virtual path.
AssetId id = AssetId::fromPath("assets://sprites/hero.png");

// Typed, reference-counted handle. Copying shares ownership; the asset unloads when the
// last handle is gone (deferred to the end of the frame).
Asset<Texture> hero = assets.load<Texture>("assets://sprites/hero.png");

if (hero.isReady()) { /* use */ }
const Texture& tex = hero.get();         // asserts if not ready
```

- **`AssetId`** is the persistent identity (what scenes and maps store). In v1 it is the FNV-1a hash of the normalized virtual path (lowercase scheme, forward slashes, no `..`). The registry keeps the reverse map and **asserts on hash collisions** in debug builds.
- **`Asset<T>`** is the runtime handle: a generational slot handle plus a reference count in the registry's slot (guarded by the registry's mutex, so handles are copied and dropped on any thread).
- **Unloading** happens at the end of the frame for slots whose count reached zero, after the renderer's deferred destruction rules for GPU objects.
- Loading the same path twice returns the same slot.
- **Today** (`<teserra/assets/asset_id.hpp>`, `<teserra/assets/asset_registry.hpp>`, #80): `AssetId::fromPath()` and `normalizeAssetPath()`; `AssetRegistry::load<T>(path, create)`, where `create` returns `Result<T>` and runs only when the path is not loaded yet, and `endFrame()`; `Asset<T>` with `isReady()`, `get()` and `id()`. A failed `create` is logged once with the path and leaves a slot that is not ready, deduplicated like a loaded one, so a missing file logs one error. `create` may load other assets (dependencies); an asset that loads itself asserts. Unloading an asset releases the assets it holds, and the same `endFrame()` unloads those too. Slot types are checked in debug builds through the address of a per-type tag variable, which needs no RTTI and no `ecs::TypeKey`. The registry must outlive its `Asset<T>`s (asserted when it is destroyed). `load<T>(path)` with registered loaders (#81) will read the bytes through the mount points (`MountTable`, #82) and pass the loader to the same path.

## Loaders

```cpp
template <typename T>
class AssetLoader {
public:
    virtual ~AssetLoader() = default;
    virtual std::span<const std::string_view> extensions() const = 0;
    virtual Result<T> load(AssetLoadContext& ctx, std::span<const std::byte> bytes) = 0;
};
```

- Loaders are registered per type: `assets.registerLoader<Texture>(std::make_unique<TextureLoader>(device))`. The **renderer** registers `Texture`, `Shader` and `Material` loaders (it owns the `rhi::Device`). The asset module itself provides `ImageData` (stb_image), `TiledMap` ([Tiled maps](#tiled-maps)) and `GltfModel` ([glTF models](#gltf-models)); the scene layer turns a `TiledMap` into a `Tilemap` and a `Tileset`, and a `GltfModel`'s images into textures.
- `AssetLoadContext` provides file access through mount points, the ability to load dependencies (`ctx.load<Texture>(path)`), and the asset's import settings (sRGB, filtering, `pixelsPerUnit`) from an optional sidecar `<file>.tmeta` (v1: optional, defaults apply).
- Loaders return `Result<T>`. A failure is logged once with the path, and the handle resolves to a **fallback asset** (magenta/black checkerboard texture, error shader, empty tileset), so a missing file never crashes a game in development.
- **Today** (`<teserra/assets/asset_registry.hpp>`, #81): `AssetLoader<T>`, `AssetLoadContext` (`path()`, `load<T>()` for dependencies, `readFile()` for other files, `openRead()` for a file read in parts) and `AssetRegistry::registerLoader<T>()` / `load<T>(path)`.
- A loader may name its type with `typeName()` ("Texture"; the engine's loaders do). `AssetRegistry::forEach()` (#301) reports every asset as an `AssetInfo`: its path, that type name, its `AssetState` (`Loaded`, `Fallback`, `Failed` or `Loading`; an asset is never seen half-loaded) and the handles that refer to it. The debug UI's Assets window lists them.
  - The loader is chosen by the asset type and the path's extension, compared without case; extensions are registered lowercase and without the dot, and two loaders of one type cannot claim the same one. `.png` can be an `ImageData` and a `Texture`, because the type is part of the key. Loaders are stored type-erased, so a new asset type (a mesh) needs only its loader.
  - `load<T>(path)` reads the file through the registry's `MountTable` (`AssetRegistryConfig::mounts`) and goes through `load<T>(path, create)`, so deduplication and the single error log with the path work the same for both. A type without a loader for the extension, and a registry without a mount table, fail with `Unsupported`.
  - `assets::ImageLoader` makes `ImageData` from `.png` files. The renderer's `<teserra/renderer/assets.hpp>` has `renderer::Texture` (an `Rgba8Srgb` texture with one mip level, named after its path; `Texture::create(device, size, texels)` makes one from texels drawn in code, #250) with `TextureLoader` (`.png`), and `renderer::Shader` (a shader module and its stage) with `ShaderLoader` (`.tshader`); `renderer::registerAssetLoaders(registry, device)` registers both. Both asset types own their GPU object and destroy it when they unload; the device keeps it until no frame in flight uses it.
  - `engine::App` owns the registry (`app.assets()`), reading through `app.mounts()`, with `ImageLoader` and, when it has a device, the renderer's loaders. It calls `endFrame()` after each frame, and it is destroyed after the scenes and before the device.
  - Import settings come from the `<file>.tmeta` sidecar ([import settings](#import-settings), #228).

### Fallback assets

A failed load (missing file, broken data, no loader) resolves to the **fallback** of its type, so the game shows something obviously wrong instead of crashing or drawing nothing (#83):

```cpp
registry.setFallback(std::move(checkerboard));               // every failed Texture
registry.setFallback(std::move(errorVertex), ".vert.tshader"); // failed Shaders whose path ends so
Asset<Texture> hero = registry.load<Texture>("assets://missing.png");
hero.isReady();     // true: get() returns the fallback
hero.isFallback();  // true; isLoaded() is false
```

- Fallbacks are registered per type with `AssetRegistry::setFallback<T>(fallback, pathSuffix)`, created once at startup and owned by the registry until it is destroyed. A path suffix (compared without case) lets one type have several: the longest matching suffix wins, and `""` matches every path. Failed slots that exist already are bound when a fallback is added.
- `isReady()` means "`get()` may be called": the asset loaded or a fallback is bound. `isLoaded()` and `isFallback()` tell them apart. A failed load of a type without a fallback is not ready, and `get()` asserts.
- The error is still logged once per failed load, with the path, so a game that keeps its handle logs one error for a missing file.
- The renderer's `registerAssetLoaders()` creates its fallbacks: an 8×8 `Rgba8Srgb` texture of magenta and black 4×4 checks (magenta at the top left), an error vertex shader for `.vert.tshader` paths (no inputs, its triangles are empty) and an error fragment shader for `.frag.tshader` paths (opaque magenta, no inputs or bindings). `teserra_add_shaders()` names blobs after their sources, so the stage is in the path; other shader paths have no fallback.

## Background loading

`loadAsync<T>(path)` (#967) loads an asset without stopping the frame:

```cpp
Asset<Texture> boss = assets.loadAsync<Texture>("assets://boss.png");         // returns at once
Asset<Texture> icon = assets.loadAsync<Texture>("assets://icon.png", AssetPriority::High);

if (boss.isLoading()) { /* not yet */ }
if (boss.isReady())   { /* loaded, or failed with a fallback */ }
bar.value = assets.loadProgress().fraction();
```

- **What runs where:** the registry has one loading thread, started by the first `loadAsync()`. It reads the file, its sidecar and its stamps, and calls the loader's `prepare()`, which does what needs neither the main thread nor another asset: `ImageLoader` and `TextureLoader` decode the image, `AudioClipLoader` decodes a clip that is not streamed, `GltfModelLoader` parses the model and its buffers. The main thread then calls `load()`, which takes that result from `AssetLoadContext::prepared<T>()`, and uploads. A loader without a `prepare()` works as well: only its file is read in the background.
- **Why not a job:** `JobSystem::wait()` runs any queued job, so the main thread could pick up a long decode in the middle of a frame.
- **Finishing:** `finishLoads(budget)` makes the assets that are read until the budget is used up, at least one if any is read. The App calls it at the start of each frame with `AppConfig::assetLoadBudget` (2 ms). One big upload can still take longer than that. `waitForLoads()` finishes all of them now.
- **The same slot:** a path that is loading already is not loaded twice. `load()` of an asset that is loading finishes it before it returns, so both can be used for one path.
- **Order:** `AssetPriority::High` before `Normal` before `Low`, and in the order asked within one.
- **Failures** are logged once and bind the fallback, as with `load()`. While it loads, an asset has no fallback: `isReady()` is false and `get()` asserts.
- **Dropping** every handle cancels the load at the end of the frame. A file that is being read then is read to its end and thrown away.
- **Progress:** `loadProgress()` counts the assets that ended and all those asked for since the last time none was left. It starts again with the next `loadAsync()`.
- **Dependencies** (#1000): `prepare()` names what `load()` will ask for with `context.dependsOn<Texture>(path)`. Those are loaded in the background as well, with the priority of the asset that needs them, and `load()` runs when all of them have ended, well or not. The loaders of sprite sheets, animation clips, materials, material instances and UI themes (#1004) name all that they use, so a clip brings its sheet and texture. What is not named is loaded by `load()`, on the main thread. Assets that need each other assert, as with `load()`.
- **Atlases** (#1069): the images of a `.tatlas` file and the frames of an Aseprite file are read, decoded and packed on the loading thread, and only the texture is made on the main thread.
- **Replays:** while one is recorded or played, each frame waits for all loads, so an asset is ready on the same frame in both runs.
- With `AppConfig::workerThreads` 0 there is no loading thread, and `finishLoads()` reads the files itself.

## File extensions

Every file format the engine defines has its own extension, `t` and the kind ([ADR-0039](../adr/0039-own-file-extensions.md)), so a file's name says what it is to the editor, a file dialog or a search. The text formats are still JSON inside.

| Format | Extension | Loaded as |
|---|---|---|
| Scene | `.tscene` | `scene::SceneFile` |
| Prefab | `.tprefab` | `scene::Prefab` |
| Property clip | `.tclip` | `scene::ClipFile` |
| Sprite sheet | `.tsheet` | `renderer::SpriteSheet` |
| Texture atlas | `.tatlas` | `renderer::SpriteSheet` |
| Sprite clip | `.tanim` | `renderer::AnimationClip` |
| Material | `.tmat` | `renderer::Material` |
| Material instance | `.tmatinst` | `renderer::MaterialInstance` |
| Import settings | `<file>.tmeta` | `AssetImportSettings` |
| Animator | `.tanimator` | text for `scene::parseAnimatorDef()` |
| State machine | `.tfsm` | `scene::StateMachineFile`, text for `scene::parseStateMachine()` |
| Dialogue | `.tdialogue` | text for `scene::DialogueDef::parse()` |
| Language table | `.tlang` | `AppConfig::languageFiles` |
| Achievements and stats | `.tachieve` | `ServicesSettings::achievementsFile`, `assets::AchievementsFile` |
| Rich presence | `.tpresence` | `ServicesSettings::presenceFile`, `assets::PresenceFile` |
| Compiled shader | `.tshader` | `renderer::Shader` |
| Font | `.tfont` | `renderer::Font` |
| Pack | `.tpak` | a mount's files ([pack files](#pack-files)) |

- **Old names still load.** Each JSON loader also reads `.json`, the extension of the `<name>.<kind>.json` files made before ADR-0039, and a sidecar is looked for as `<file>.tmeta`, then `<file>.asset.json`. A file moves to its new name when it, and the paths that name it in other files and in code, are renamed; the old names go no sooner than 2.0.
- **Foreign formats keep their extensions:** `.png`, `.wav`, `.ogg`, Tiled's `.tmj` and `.tsj`, `.gltf` and `.glb`, BMFont's `.fnt`, Aseprite's files (`.aseprite`, `.ase`, read by `AsepriteLoader`) and its JSON export (`.json`, read by the sheet loader).
- **Files a game names itself**, such as saves and settings in `user://`, keep the name it gives them.

## Sprite sheets

A sprite sheet names rectangular regions of one texture (`renderer::SpriteSheet`, `<teserra/renderer/sprite_sheet.hpp>`, #84). The renderer owns it because it holds an `Asset<Texture>`, which keeps the texture loaded while the sheet lives.

```cpp
Asset<Texture> texture = app.assets().load<Texture>("assets://sprites.png");
SpriteSheet sheet = *SpriteSheet::grid(texture, {.cellSize = {16, 16}, .namePrefix = "hero"});
level.add<SpriteRenderer>(hero, scene::spriteFromSheet(sheet, *sheet.find("hero3")));
```

- **Regions** (`SpriteRegion`) are a name, a top-left texel and a size in texels, with the origin at the texture's top-left corner ([ADR-0024](../adr/0024-coordinate-conventions.md)); `regionUv(textureSize, position, size)` turns them into `UvRect`s. Region indices follow the order of the regions, and `find(name)` looks one up.
- **Grids** (`SpriteSheet::grid(texture, SpriteGrid)`): cells of `cellSize` after a `margin`, with `spacing` between them, row by row from the top left, named `<namePrefix><index>`. `count` limits the cells, and 0 takes every cell that fits whole. A zero cell size or more cells than fit are `InvalidArgument`, and a texture that is not ready is `NotFound`.
- **Nine-slice borders:** a region, or a grid for all its cells, may give `"border": [left, top, right, bottom]` in texels, used by UI panels ([ui.md](ui.md#widgets)).
- **World size:** `worldSize(region)` is the region's texels divided by the sheet's `pixelsPerUnit` (default 16, `kDefaultPixelsPerUnit`), so 16-pixel art fills one world unit.
- **Missing textures:** when the texture is a fallback, every region shows the whole fallback (`uv()` is the full texture), and a grid makes the `count` cells asked for (at least one), so a game whose sheet file is missing still runs and logs one error.
- **Sprites:** `scene::spriteFromSheet(sheet, region)` (or by name) makes a `SpriteRenderer` with the region's texture, UVs and world size. `SpriteRenderer` holds the texture as an `Asset<renderer::Texture>`, so sprites keep it loaded (#339). `Asset<T>::edit()` changes a loaded asset in place for every holder, e.g. a material instance's parameters.
- **Sheet files** (#231): `renderer::SpriteSheetLoader`, registered with the renderer's loaders, loads `Asset<SpriteSheet>` from sheet files, JSON named `<name>.tsheet` ([file extensions](#file-extensions)):
  - the `texture`, a virtual path or a path relative to the sheet file, loaded as a dependency;
  - an optional `pixelsPerUnit`;
  - either a `grid` (`cellSize`, and optionally `margin`, `spacing`, `count`, `namePrefix`, as in `SpriteGrid`) or a list of `regions` (`name`, `position`, `size` in texels).

  Arrays like `[16, 16]` are `[x, y]`. A missing texture gives the sheet with the fallback, as in code. Malformed files fail once with the path and the field: JSON errors with line and column, missing or mistyped fields, both or neither of `grid` and `regions`, and regions outside the loaded texture.

  ```json
  {"texture": "characters.png", "pixelsPerUnit": 16,
   "grid": {"cellSize": [16, 16], "count": 6, "namePrefix": "hero"}}
  ```

- **Aseprite exports** (#437): the same loader reads the JSON that `aseprite --format json-array --sheet hero.png --data hero.aseprite.json --list-tags` writes, recognized by its `meta` and `frames`. The image beside it is the texture, each frame a region named by its `filename`, and each frame tag a `SheetClip` (`clips()`, `findClip(name)`) with the frames' durations: forward and reverse loop, ping-pong tags ping-pong, and a tag that repeats once plays once. Rotated and trimmed frames are refused. `pixelsPerUnit` is the default 16.

## Texture atlases

A texture atlas packs many images into one texture, so sprites cut from them draw in one batch ([ADR-0049](../adr/0049-texture-atlases.md), #607). An atlas file, JSON named `<name>.tatlas`, lists the images; `renderer::AtlasLoader`, registered with the renderer's loaders, packs them when the file loads and gives an `Asset<SpriteSheet>`, used like any sheet:

```json
{"images": ["coin.png", "gem.png",
            {"path": "hero_walk.png", "grid": {"cellSize": [16, 16]}},
            {"path": "panel.png", "name": "panel", "border": [4, 4, 4, 4]}],
 "padding": 1, "extrude": 0, "maxSize": 4096, "pixelsPerUnit": 16}
```

```cpp
Asset<SpriteSheet> icons = app.assets().load<SpriteSheet>("assets://ui/icons.tatlas");
level.add<SpriteRenderer>(coin, scene::spriteFromSheet(icons.get(), *icons.get().find("coin")));
```

- **Images** are virtual paths or paths relative to the atlas file, or objects with a `path`. Each is a region named after its file without the extension (`coin`), or its `name`, with an optional nine-slice `border`. A `grid` (the fields of a sheet's grid) cuts the image into cells named `<namePrefix><index>`, the image's name by default (`hero_walk0`, `hero_walk1`), so `regionsNamed()` and animation clips work as with sheets. Every region is packed on its own.
- **Packing** (`assets::packAtlas()`, `<teserra/assets/atlas.hpp>`): the smallest power-of-two atlas up to `maxSize` (default 4096) that holds every region, largest first, without rotation; `padding` transparent texels between regions (default 1) and each region's edge repeated `extrude` texels outward (default 0; 1 or 2 for art drawn at fractions of a texel or with mips). The same file always packs the same way. The packer is plain CPU code on `ImageData`, for a build step or the editor too.
- **Import settings:** the atlas's `.tmeta` makes its texture linear (`"srgb": false`) or mipmapped, as a PNG's.
- **Hot reload:** a changed atlas file packs again and replaces the sheet in place. The texture is named after its texels, so sprites made before keep the old one until they are made again. A change to one of the images is seen when the atlas file reloads.
- **Errors** name the image (`image 2: cannot read 'assets://ui/gone.png'`) or the field: malformed JSON, missing or mistyped fields, two regions of one name, an image that is not a PNG, and images that do not fit in `maxSize` (`Unsupported`).

## Aseprite files

The files Aseprite saves (`.aseprite`, `.ase`) load as sprite sheets directly, without an export (#607). `assets::readAseprite()` (`<teserra/assets/aseprite.hpp>`) reads a file into frames, tags and slices, and `renderer::AsepriteLoader`, registered with the renderer's loaders, makes an `Asset<SpriteSheet>` of it:

```cpp
Asset<SpriteSheet> knight = app.assets().load<SpriteSheet>("assets://sprites/knight.aseprite");
const SheetClip* walk = knight.get().findClip("walk");     // a frame tag
const std::optional<usize> first = knight.get().find("knight0");
```

- **Frames:** each frame is its visible image layers composed bottom to top with the cels' and layers' opacity and each cel's z-index; a layer in a hidden group is hidden. RGBA, grayscale and indexed files are read; raw, compressed and linked cels. Frame `i` is the region `<file name><i>` (`knight0`, `knight1`). Every blend mode is drawn as normal for now, and tilemap layers are left out.
- **Tags** become `SheetClip`s, as with the JSON export: forward and reverse tags loop, ping-pong tags ping-pong, a tag that repeats once plays once, each frame showing for its own duration.
- **Slices** become regions of their name, cut from the frame of their first key where they lie on the canvas, with the nine-slice borders of a slice with a center (UI panels). Pivots and later keys are not read yet.
- **Packing:** the frames and slices are packed into one texture like an [atlas](#texture-atlases) (padding 1), and the file's `.tmeta` makes it linear or mipmapped. `pixelsPerUnit` is the default 16.
- **Hot reload:** with hot reload on, saving in Aseprite reloads the sheet in place within the next poll (250 ms). As for an atlas, sprites made before keep the old texture until they are made again.

## Animation clips

An animation clip names which regions of a sheet play, in what order and how fast (`renderer::AnimationClip`, `<teserra/renderer/animation_clip.hpp>`, #437), so an artist retimes a walk cycle without a rebuild. `scene::SpriteAnimation::clip` plays one ([sprite animation](renderer.md#sprite-animation)).

- **Clip files**, JSON named `<name>.tanim`, name their `sheet` (a `.tsheet` or an Aseprite export, relative to the clip file or a virtual path) and at most one of `frames` (region indices), `prefix` (region names starting with it) or `tag` (a sheet clip, with its durations and mode); none of them plays every region. Optional: `fps` (default 10; with a tag it replaces the durations), `mode` (`"loop"`, `"once"`, `"pingpong"`) and `durations` in milliseconds, one per frame.

  ```json
  {"sheet": "hero.tsheet", "prefix": "walk", "fps": 8}
  {"sheet": "hero.aseprite.json", "tag": "hurt", "mode": "once"}
  ```

- **Resolved at load:** a clip stores region indices, so playing it costs no names. A sheet whose regions change does not re-resolve its clips until their own files change; a frame that names no region is skipped.

## Import settings

An asset file may have a sidecar next to it, `<file>.tmeta`, with its import settings (#228; a sidecar named `<file>.asset.json`, the name before [ADR-0039](../adr/0039-own-file-extensions.md), is read when there is no `.tmeta`). `AssetRegistry::load<T>(path)` reads it through the mount points before calling the loader, and the loader sees the settings as `AssetLoadContext::settings()`.

```json
{"srgb": false, "mipmaps": true}
```

- `AssetImportSettings`:
  - `srgb` (default `true`): `TextureLoader` makes `Rgba8Srgb` textures, or `Rgba8Unorm` for data such as normal maps and masks;
  - `mipmaps` (default `false`): `TextureLoader` creates the full mip chain and generates it on the GPU;
  - `stream` (default `false`): `audio::AudioClipLoader` streams the clip from disk, reading and decoding it while it plays instead of when it loads ([audio](audio.md#clip-files), [ADR-0040](../adr/0040-streaming-music-from-disk.md));
  - `loopStart` (default `0`): the frame a looping voice of an audio clip starts over at, so a track's intro plays once ([audio](audio.md#clip-files)). A negative number or one that is not an integer fails the load.
  - `filter` (`"default"`, `"nearest"` or `"linear"`; default `"default"`) and `wrap` (`"clamp"`, `"repeat"` or `"mirror"`; default `"clamp"`), together `TextureSampling` (`<teserra/assets/texture_sampling.hpp>`): how a texture is sampled where it is drawn. `"default"` keeps the sprite pass's filter (`SpritePassConfig::filter`, or `tilemapFilter` for tilemaps), so one smooth illustration can sit in a pixel-art game, or one crisp icon in a smooth one. `"repeat"` tiles a texture past its edges: a rope or chain drawn with `LineTexture::Tile`, a scrolling background. `Texture::sampling()` carries it, the extraction copies it into the texture's draw items (sprites, tilemap chunks, meshes, particles), and the sprite pass binds a sampler for it. A `.tatlas` file's sidecar sets the sampling of its packed texture. A hot reload of the sidecar changes the sampling at once. Another name, or a value that is not a string, fails the load.
- Without a sidecar (the file is not found), the defaults apply. A sidecar that cannot be read, holds malformed JSON or has a setting of the wrong type fails the load with the sidecar's path, logged once like any load failure.
- Keys the engine does not know are one warning that names them, so a misspelled setting does not go unnoticed. `pixelsPerUnit` is not an import setting: sprite sheets carry their own.
- Assets made in code (`load<T>(path, create)`) have no sidecar.

## JSON

JSON source formats are read through a read-only view in `<teserra/assets/json.hpp>`, over yyjson, which is private to `teserra_assets` ([ADR-0025](../adr/0025-json-yyjson.md)).

- `JsonDocument::parse(bytes)` returns `Result<JsonDocument>`. Malformed input is `InvalidData` with the line, the column and what is wrong: `line 3, column 13: unexpected character`.
- `JsonValue` views a value of a document while the document lives:
  - type tests, and `asBool`, `asInt`, `asNumber` and `asString`, which return `std::nullopt` for a missing value or another type;
  - `value["key"]` for members, where a missing member is a value that `exists()` says is not there;
  - `size()`, plus `forEach` and `forEachMember`, whose callback can return `false` to stop;
  - `typeName()` for messages.
- Loaders report missing or mistyped fields in their own words, with the context they know: the layer, the tile, the object.

## Tiled maps

v1 imports maps saved by [Tiled](https://www.mapeditor.org/) in its JSON format (#90): `assets::TiledMap` (`<teserra/assets/tiled.hpp>`) from `.tmj` files, through `TiledMapLoader`, which the App registers.

- **What loads:**
  - maps of every orientation (`TiledMap::orientation`: orthogonal, isometric, staggered or hexagonal, with `staggerAxis`, `staggerIndex` and `hexSideLength`; #588, ADR-0041) with their size, tile size, parallax origin and custom properties, finite or infinite. A hexagon's side must be shorter than the tile on the stagger axis;
  - tilesets, embedded or external `.tsj` files read through the mount points, with their image as a virtual path resolved against the file that names it (`resolveRelativePath()`), grid (tile size, margin, spacing, columns, count), tile offset (`TiledTileset::tileOffset`, pixels that move all of its art), per-tile properties and each tile's collision shapes from Tiled's collision editor (`TiledTile::collision`, #588: objects in pixels from the tile's top-left corner; a tile object, a text or a template there is an error);
  - tile layers with their data (gids, top row first) as CSV or as base64, plain or compressed with zlib or gzip (#588; stb_image's zlib decoder, which PNG uses, reads both, and gzip's checksum is checked), visibility, opacity, offset and properties;
  - the tile layers of an infinite map, whose chunks become one grid around all of them: `TiledTileLayer::start` is Tiled's tile coordinate of its first gid, which may be negative, and the tiles between chunks are 0. A layer without chunks has size 0. The grid is allocated whole, so one layer holds at most 2^24 tiles (a square of 4096 tiles on a side), and chunks spread further apart are `Unsupported`; chunks that overlap, or start more than 2^24 tiles from (0, 0), are `InvalidData`. `TiledMap::infinite` says which kind of map it is, and the map's own size stays the size Tiled keeps for it;
  - object layers with each object's id, name, class, position, size, rotation and properties, and its `TiledObjectShape` (#588): a rectangle, an ellipse (its rectangle), a point, a polygon or a polyline (`points`, relative to the position) or a tile (`gid` with its flip flags; Tiled places it by its bottom-left corner), or a text (`TiledText`, #588: the text, font family and pixel size, wrap, color as a linear `Color`, bold, italic, underline, strikeout, kerning and the horizontal and vertical alignment in its rectangle);
  - objects placed from JSON templates (`.tj`, #588): the object has the template's fields under those the map sets for it, properties by name, and `templatePath` names the template. A template's tile counts from the template's own tileset entry, so it is moved to the map's copy of that tileset (`TiledTileset::source`, the external file's path), which Tiled adds to a map that uses the template; a template whose tileset the map does not have is `InvalidData`. Each template is read once per map, with its relative paths resolved against its own file;
  - image layers (`TiledImageLayer`, #588) with their image as a resolved virtual path and whether it repeats along x and y;
  - for every layer, its visibility, opacity, offset, parallax factor and tint (Tiled's sRGB `#AARRGGBB` as a linear `Color`, #588), and its `order` among all the map's layers, bottom first, which stacks tile, object and image layers;
  - group layers (#588), flattened: a layer in a group is named by its groups and its own name (`background/hills`), is visible only if its groups are, adds their offsets to its own and multiplies its opacity, parallax factor and tint by theirs, as Tiled draws it. A group's own properties are not kept, and groups nested more than 64 deep are `InvalidData`.
- **Properties** keep Tiled's types:
  - `bool`;
  - `int` and `object` as `i64`;
  - `float` as `f64`;
  - `string` and `color` as strings;
  - `file` as a resolved virtual path.

  `TiledProperties::getBool/getInt/getNumber/getString(name)` read them.
- **Errors name what they are about**, with Tiled's tile coordinates (column, row from the top): `layer 'ground': tile (3, 2) has id 11, which is in no tileset`.
  - `Unsupported`: the chunks of an infinite map's layer spread over more than 2^24 tiles, zstd layer data, the rotation of hexagonal maps, XML templates (`.tx`; save them as JSON), TSX tilesets, image-collection tilesets and `class` properties.
  - `InvalidData`: broken JSON, missing or mistyped fields, wrong data sizes, gids of no tileset, and paths that leave their mount point.
- **Into a scene** (`<teserra/scene/tiled.hpp>`, with the renderer):
  - `tilemapFromTiled(map, tilesetIndex, pixelsPerUnit)` makes a `scene::Tilemap`. Rows are flipped so the bottom-left tile is (0, 0) and +Y is up (ADR-0024); pixels are divided by `pixelsPerUnit`. The flip uses the map's height in every map, so in an infinite map the tiles left of Tiled's column 0 get negative x, those above its row 0 get y of the height and more, and objects (`tiledPointInMap()`) stay where they were drawn over the tiles. A tilemap uses one tileset in v1, and a tile of another tileset is `Unsupported`. The map's orientation becomes the tilemap's `grid` (ADR-0041), with the stagger index turned so the rows look as in Tiled whatever the map's height; a tileset whose tiles are larger than the map's gets `artSize`, and its tile offset `artOffset`, so art stands on its cell's box as Tiled draws it. On a hexagonal map, a tile turned by 60 degrees (Tiled's diagonal flag there) is `Unsupported`, naming the layer and the tile.
  - `tilesetFromTiled(tileset, registry)` makes a `scene::Tileset` from the tileset's image and grid; a tile's bool property `solid` becomes `TileProperties::solid`, its string property `shape` (`full`, `half-bottom`, `half-top`, `half-left`, `half-right`, `slope`, `slope-low`, `slope-high`) becomes `TileProperties::shape`, and its bool property `one_way` becomes `TileProperties::oneWay` (#587). A shape with another name fails with `InvalidData` naming the tileset and the tile. A tile with collision shapes is solid unless `solid` says otherwise, and without a `shape` property it takes the shape its collision outlines: one unrotated rectangle or polygon on the outline of a whole tile, a half tile or a slope (the corners of `TileShape`, ADR-0036), to within half a pixel. A solid tile whose collision outlines none of them fails with `Unsupported`, which names the tile and says to set `shape` or `solid`: the engine's tile collision has those shapes alone, and a guess would make the game collide where the art does not.
  - `tiledObjectBounds(map, object)` places the box around an object in the map's local space, whatever its shape and the map's orientation (an isometric map's tile object stands on its bottom center, as in Tiled), and `tiledPointInMap(map, pixels)` turns one of Tiled's positions (an object's position plus one of its points: a patrol path, the corners of a zone) into it.

## glTF models

2D skeletal characters are imported from glTF 2.0 ([ADR-0038](../adr/0038-skeletal-animation-gltf.md), #589): `assets::GltfModel` (`<teserra/assets/gltf.hpp>`) from `.glb` and `.gltf` files, through `GltfModelLoader`, which the App registers. It is read on the [JSON view](#json), with no glTF library, and holds the model as glTF describes it, in glTF's units (right-handed, +Y up, as the engine's world). A [`Skeleton`](ecs.md#skeletons) poses its joints and plays its animations, and a [`SkinnedMeshRenderer`](ecs.md#skinning) draws its parts with textures from its images (`gltfPartTextures()`).

- **What loads:**
  - the buffers of a `.glb`'s binary chunk, of files next to a `.gltf` (read through the mount points, with `%20` and other escapes decoded) and of base64 `data:` URIs;
  - the one skin's joints (`GltfJoint`), ordered so a parent comes before its children, each with its parent joint, the transforms of the nodes between it and that parent that are not joints (`parentOffset`, such as Blender's armature), its rest translation, rotation and scale and its inverse bind matrix;
  - the parts (`GltfPart`): each triangle primitive of the scene's mesh nodes, in the scene's order, with positions, texture coordinates, four joints and weights per vertex (normalized to add up to 1), indices, and its material's base color factor and texture. A mesh under a joint with no skin of its own (a cutout part) is put into the bind pose and weighted to that joint, so every part is skinned the same way;
  - images (`GltfImage`) as a resolved virtual path, or as bytes with their MIME type when they are in a data URI or a buffer view;
  - animations (`GltfAnimation`) of the joints' translation, rotation (x, y, z, w, normalized) and scale with linear or step keys, their duration (the last key) and their events, from `extras.events` (`[{"t": 0.4, "name": "footstep"}]`), sorted by time.
- **Ignored**, because a 2D character looks the same without them: cameras, lights, normals, tangents, other materials' values and texture samplers.
- **Errors name what they are about**: `mesh 'body': vertex 4 names joint 9, but the skin has 6`.
  - `Unsupported`: glTF 1.0, required extensions, a model with no skin or with more than one, primitives other than triangles, morph targets, more than four joints per vertex, sparse accessors, a mesh that is neither skinned nor under a joint, joints placed by a matrix, cubic spline keys, channels of nodes that are not joints, and URIs other than files next to the model and base64 data.
  - `InvalidData`: broken JSON or `.glb` chunks, missing or mistyped fields, indices out of range, accessors that do not fit their buffers, vertices without weight, keys whose times do not increase, and paths that leave their mount point.

## Image decoding

`decodeImage(bytes, config)` (`<teserra/assets/image.hpp>`) turns a PNG file in memory into an `ImageData`: width, height, `ImageFormat::Rgba8` and tightly packed pixels, with row 0 as the top row of the file ([ADR-0024](../adr/0024-coordinate-conventions.md)). The texture loader builds on it.

- **Formats:** PNG only in v1. Grayscale, RGB, palette and 16-bit images are converted to RGBA8, and images without alpha get an alpha of 255. JPEG or TGA would each be one stb define plus a test.
- **Color space** is not part of `ImageData`: the loader's import settings decide whether a texture is `Rgba8Srgb` or `Rgba8Unorm` ([ADR-0010](../adr/0010-stb-image-decoding.md)).
- **Limits:** `ImageDecodeConfig::maxDimension` (default 16384 pixels per side, the smallest `MAX_TEXTURE_SIZE` that OpenGL 4.5 allows) and `maxSizeInBytes` (default 256 MiB) are checked against the header before anything is decoded or allocated. An image over either limit is `Unsupported`; empty, malformed, truncated and non-PNG data is `InvalidData`.
- **stb_image** is private to `teserra_assets` and compiled in one translation unit: with `STB_IMAGE_STATIC`, so a game can compile its own copy; without file access; with `TESERRA_ASSERT` for its assertions; and with its allocations going through `operator new`, so they count like the engine's own.
- **Trust:** asset files are trusted developer content in v1. stb_image is not hardened against hostile files ([SECURITY.md](../../SECURITY.md)).

## Mount points and files

- Virtual paths: `assets://` maps to the game's asset directory (default `<executable dir>/assets`), `engine://` to the engine's built-in assets (default `<executable dir>/engine`). Mounts are configured in `AppConfig::mounts`.
- All file access goes through `platform::FileSystem`; loaders receive bytes, not paths. This keeps archives and hot reload possible later without touching loaders. A loader that reads its file in parts (an audio clip streamed from disk) says so with `readsWholeFile(settings)`: it then gets no bytes and opens the file through the mount points with `AssetLoadContext::openRead()` ([ADR-0040](../adr/0040-streaming-music-from-disk.md)).
- A virtual path is `<scheme>://<relative path>`. The scheme is a letter followed by letters, digits, `-` or `_`, compared without case. The relative path uses `/` (`\` counts as `/`), and every component is a name: **empty components, `.` and `..` are rejected, not collapsed**, so a path cannot leave its mount and each file has one spelling, and therefore one `AssetId`. `:` is rejected after the scheme, so drive letters and Windows stream names never reach the file system. Names keep their case, because Linux file systems are case-sensitive.

```cpp
assets::MountTable& mounts = app.mounts();
mounts.resolve("assets://sprites/hero.png");   // "<executable dir>/assets/sprites/hero.png"
mounts.readFile("assets://sprites/hero.png");  // Result<std::vector<std::byte>>
mounts.resolve("assets://../save.dat");         // InvalidArgument
```

- **Today** (`<teserra/assets/mount_table.hpp>`, #82): `MountTable` with `mount()`, `unmount()`, `directory()`, `resolve()`, `readFile()`, `openRead()` (a `FileReader` that reads the file in parts) and `writeFile()`, whose errors name the virtual path; a scheme without a mount is `NotFound`. `engine::App` owns one on the platform's file system (`app.mounts()`): `AppConfig::mounts` (`{scheme, directory}`) adds schemes or replaces the defaults, a relative directory is relative to the executable's directory, and initialization fails if a listed directory does not exist or a scheme is invalid or listed twice. The default directories may be missing, so a game without files still starts. Built-in engine assets (the sprite shaders) are still embedded in the renderer, so `engine://` has nothing to read yet.

- **Sources** (ADR-0035, #585): a scheme has an ordered list of sources, each a directory (`mount()`, `overlay()`) or a pack (`mountPack()`). `readFile()`, `openRead()` and `stamp()` look through them from the last one added to the first and take the first that has the path, so a directory added over a pack replaces the pack's files of the same path and adds new ones. `writeFile()` writes to the directory added last and fails with `NotFound` for a scheme that has only packs. An entry's stamp is its pack's time with the entry's size. A pack whose file changes (another time or size) is opened again before the next read, open or stamp, so hot reload reads a pack that was replaced as it is now; until the new file is a valid pack, reads fail with its error and the assets keep what they had. `openRead()` of a stored entry reads its range of the pack file through a reader of its own, so music streams from a pack as from a folder; a compressed entry is decompressed when it is opened, because an LZ4 block cannot be read in parts. `resolve()` gives the file system path of the directory source that has the file (or of the one written to, when none has), and `NotFound` for a scheme with only packs; `directory()` is the directory written to and is empty for packs, so `isMounted()` is the question of whether a scheme exists.

## Pack files

An exported game ships each mount point's files in one pack file ([ADR-0035](../adr/0035-pack-files-and-mods.md), #585): `assets.tpak` for `assets://` and `engine.tpak` for `engine://`.

- **The format** (`<teserra/assets/pack_file.hpp>`), little-endian and versioned (`kPackFormatVersion`): a 32-byte header (magic `TPAK`, the version, the entry count, the offset and size of the table of contents), the entries' bytes, each on a multiple of 16 bytes (`kPackAlignment`), and the table of contents at the end. The table lists every entry with its path relative to the mount (`/` separators, every component a name, as in a virtual path), its offset, size, stored size, codec and a 64-bit FNV-1a content hash (`packContentHash()`), sorted by the bytes of the path, so finding a file is a binary search over a table read once.
- **Codecs:** an entry is stored as it is (`PackCodec::Stored`) or as one LZ4 block (`PackCodec::Lz4`). LZ4 is private to `teserra_assets` and compiled into `src/pack_file.cpp` only.
- **Writing:** `writePack(files)` takes `PackInput`s (`{path, bytes, compress}`) and returns the pack's bytes. A file is compressed only when that makes it at least an eighth smaller; `compress = false` stores it as it is, for formats that are compressed already (PNG, OGG, fonts) and for files read in ranges. The output depends only on the files: entries are sorted and the settings are fixed, so the same files give the same bytes. An invalid path, a path longer than 65535 bytes or a path given twice (`\` counts as `/`) is `InvalidArgument`.
- **Reading:** `PackFile::open(fileSystem, path)` opens the file with `FileSystem::openRead()`, keeps it open and reads the table of contents. `find(path)` returns an entry or `nullptr`, `read(entry)` and `readFile(path)` its content, `entries()` all of them. A file that is not a pack, a pack of another version and a table that is truncated, unsorted, lists a path twice or an unknown codec, or points outside the file are `InvalidData` with the pack's name; so is an LZ4 block that does not decompress to its size. Debug builds check an entry's hash on every read; `verify()` checks every entry in any build, for the pack tool.
- **Not protection:** a pack is neither encrypted nor signed.
- **Mounting:** the App mounts `<executable dir>/assets.tpak` as `assets://` if the file exists, and the `assets` directory otherwise; the same for `engine.tpak` and `engine://`. `AppConfig::mounts` may name a pack for any scheme with a path that ends in `.tpak` (a listed pack that is missing or damaged fails initialization), so a development build and an export run the same code. The log names each default pack that is read, and warns when the folder of the same name is next to it, since a pack left beside a development build hides every edit of the folder.
- **The tool:** `teserra_pack create|list|extract|verify` ([build and CI](../guides/build-and-ci.md#pack-tool)) writes and inspects packs, with the policy of what is stored as it is (compressed formats and files streamed by their sidecar).
- **In CMake:** `teserra_pack_assets(target)` ([build and CI](../guides/build-and-ci.md#using-teserra-in-your-game)) makes `assets.tpak` next to the target's executable as a build step.
- **Export:** the game template's `export` preset packs its assets, a CI step builds and runs it on Windows and Linux, and the [export guide](../guides/exporting-a-game.md) walks through it.

## Mods

`AppConfig::mods` ([ADR-0035](../adr/0035-pack-files-and-mods.md)) is the game's choice about players changing its files.

- **`ModPolicy::Disabled`** (the default): `assets://` is read from what the game ships, its pack in an export. A loose `mods` or `assets` folder next to the executable that the game did not mount is never read.
- **`ModPolicy::Enabled`:** if `<executable dir>/mods` exists, the App adds it over `assets://` (`MountTable::overlay()`), so a file there replaces the file of the same path and a new path adds one. Players copy files into the folder and need no tool. `MountTable::directory("assets")` is then the mods folder, which is also where `writeFile()` writes.
- **Only files:** `engine://` is never modded, because the engine's shaders and fonts must match its binary, and no code is loaded; scripting is a separate decision ([ADR-0014](../adr/0014-scripting-deferred.md)).
- **Not protection:** a policy of `Disabled` only stops the engine from reading loose files; it does not stop a player from rewriting the pack.

## Save data

A game keeps its progress and settings in the user's data directory, not next to the executable (#442). The directory (`FileSystem::userDataDirectory()`: `%APPDATA%\<name>` on Windows, `$XDG_DATA_HOME/<name>` or `~/.local/share/<name>` on Linux) and the replace-by-rename write of `FileSystem::writeFile()` come from the platform layer ([platform-abstraction.md](platform-abstraction.md)); this is the part on top.

- **`user://`:** `AppConfig::userDataName` mounts that directory as `user://`, writable. Empty (the default) mounts nothing, so a game that saves nothing creates no folder. A `user` entry in `AppConfig::mounts` replaces it, which is how tests and tools use a temporary directory. If the folder cannot be created the game runs without the mount, with a warning: loading finds no save and saving fails.
- **Writing:** `MountTable::writeFile("user://progress.json", bytes)` resolves the path like `readFile()` and writes `<file>.tmp`, then replaces the file with it, so a crash while writing leaves the previous file. The mount's directory must exist.
- **`JsonWriter`** (`<teserra/assets/json_writer.hpp>`): builds JSON text with `beginObject()`, `key()`, `integer()`, `number()`, `string()` and the rest. The parser in `json.hpp` stays read-only. Strings are escaped, a real number is written so that it reads back exactly, and NaN and infinity become `null`. A mistake in the call order asserts in debug builds.
- **`SaveData`** (`<teserra/assets/save_data.hpp>`): one JSON object at a virtual path, whose first member is `"version"`.

```cpp
assets::SaveData save{app.mounts(), "user://progress.json"};
assets::SaveLoad loaded = save.load();           // never fails
if (loaded.status == assets::SaveStatus::Loaded) {
    const i64 embers = loaded.document->root()["embers"].asInt().value_or(0);
    // loaded.version tells which layout the file has, so an older file can be migrated
}                                                 // Missing or Corrupt: use the defaults
(void)save.save(1, [&](assets::JsonWriter& json) { json.key("embers").integer(embers); });
```

- **Load never fails:** a missing file is `SaveStatus::Missing` (a first run). A file that cannot be parsed, is not an object or has no integer `"version"` is `SaveStatus::Corrupt`: a warning is logged, its bytes are written to `<path>.bad` (replacing an older one) so the player's data can be recovered by hand, and the game starts with its defaults. The file itself is left alone until the next `save()` replaces it.
- **Migrations are the game's:** the engine writes and checks the `"version"` member only. Reading older layouts is a `switch` in the game on `SaveLoad::version`.
- **Not here:** cloud saves, encryption, binary formats, save slots. Unknown members are kept by nobody: a game writes everything it wants to keep.

## Hot reload

An asset file edited while the game runs shows up in the game within half a second (#139). The App turns it on in debug builds of the game (`AppConfig::hotReload`), and `--hot-reload` turns it on in any build.

- **What is checked:** every asset that `load<T>(path)` read through its loader, with its sidecar. `AssetRegistry::reloadChanged()` compares each file's `platform::FileStamp` (last write time and size, through `MountTable::stamp()`) with the one it was read with. The App calls it every `HotReloadSettings::interval` (250 ms). Assets made in code with `load(path, create)` are never checked.
- **Settling:** a changed file is read only when the next check finds it unchanged again, so a file is not read while an editor is still writing it. That puts a reload between one and two intervals after the save. A missing file is waited for, because some editors delete a file before writing it again.
- **Reloading in place:** the registry calls the loader's `reload(context, bytes, asset)`, which updates the asset at its address, and bumps `Asset::version()`. Anything holding the asset keeps working, and anything built from it can rebuild when the version changes. A failed reload is logged once per change as a warning, and the asset keeps what it had, so a half-finished edit never breaks the running game. An asset whose load had failed is loaded with `load()` once its file is fixed, replacing the fallback. `AssetRegistry::reload(id)` reloads one asset at once.
- **Which types reload** (a loader opts in by overriding `reload()`; the default is `Unsupported`, logged as a warning):

| Type | On reload |
|---|---|
| `Texture` | The new texels are written into the same GPU texture, and its mips are generated again, so every copy of its handle (`SpriteRenderer::texture`, materials, tilesets) shows the change. A new size, color space or mip setting cannot be made in place: it is refused with a message until the game restarts. |
| `ImageData` | Decoded again into the same object. |
| `SpriteSheet`, `AnimationClip` | Parsed again into the same object (#437): sprites animating them show the new regions, frames and timing on the next frame. Sprites that copied a sheet region by hand keep their UVs. |
| `Shader` | A new module and reflection from the changed `.tshader` (#1016). The materials made of it build themselves again before they are drawn ([renderer](renderer.md#hot-reload-of-shaders-and-materials)). |
| `Material`, `MaterialInstance` | Built again from the changed file (#1016), with the values that the game set in code kept. |
| `TiledMap`, `GltfModel`, `AudioClip` | Not yet: a sound may be playing while it changes. |

- **Why polling, not change notifications:** comparing stamps of the files that are loaded needs no OS API (ReadDirectoryChangesW, inotify), handles editors that save by replacing the file, and costs two `stat`s per asset every 250 ms. The editor will need notifications for new and renamed files in whole directories. They can feed the same `reload()` path later.

## Importing vs runtime formats

v1 loads **source formats** directly to keep the pipeline small: PNG via stb_image, shaders as `.tshader` produced at build time ([ADR-0017](../adr/0017-shader-pipeline.md)), Tiled maps as JSON, characters as glTF. This is fine for 2D and for v0.1 load times. The future cooker converts sources into runtime formats in a build step without changing the runtime API, because loaders are selected by asset type and extension.

## Lifetime diagram

```mermaid
stateDiagram-v2
    [*] --> Requested: load<T>(path)
    Requested --> Ready: loader succeeded
    Requested --> Failed: loader error (logged)
    Failed --> Ready: fallback bound
    Ready --> Unloading: refcount == 0
    Unloading --> [*]: end of frame (GPU-safe)
    Ready --> Ready: hot reload bumps version
```

## Future

- **Hot reload of more types:** Tiled maps, models and sounds; directory-wide change notifications for the editor.
- **Large textures in the background:** uploading them in parts, over several frames.
- **GUIDs and `.meta` files:** needed once the editor can rename/move assets.
- **Cooker:** offline conversion, texture compression, baked atlases (calling `packAtlas()`), binary tilemaps, archive packing.
