# Renderer

The renderer turns plain render data into RHI command lists. It is built **only on the RHI**: it never sees a backend, a window system or the ECS. v1 renders 2D content (sprites, tilemaps, debug shapes); every structure is chosen so a 3D renderer can be added beside it without changing the foundation.

Related: [RHI](rhi.md), [ADR-0024 conventions](../adr/0024-coordinate-conventions.md), [ADR-0017 shaders](../adr/0017-shader-pipeline.md), [assets](assets.md), [ECS](ecs.md).

## Scope

| v1 (v0.1) | Future |
|---|---|
| Frame structure with frames in flight and per-frame upload ring buffers | Render graph with automatic resource lifetimes and barriers (v2) |
| Ordered pass list (scene 2D, debug, composite) | 3D passes: depth prepass, opaque, transparent, shadows, post-processing (v2) |
| Camera with orthographic **and** perspective projection (perspective tested, not used by 2D features) | Multiple views per frame for split screen, minimaps (data model already supports a list) |
| Sprite batcher, tilemap chunk rendering | Instanced sprites, particles, text rendering (v0.2+) |
| Materials: shader + pipeline state + parameters + textures | Material graphs, PBR materials (v2) |
| Offscreen render targets, composite to swapchain with integer scaling | MSAA (an HDR target, tone mapping and 2D [post-processing](#post-processing) came with #435) |
| Debug draw (lines, rectangles, circles, 3D-capable) | Debug draw for meshes, gizmos (editor) |

## Inputs: render data, not entities

The scene layer **extracts** what is visible into a `FramePacket`, a set of plain arrays the renderer owns and reuses each frame:

```cpp
struct RenderView {             // one per camera that renders this frame
    CameraData camera;          // view, projection, viewProjection, position, viewport
    RenderTargetHandle target;  // null = main scene target
    Color clearColor;
    i32 order;                  // views render in ascending order
};

struct SpriteDrawItem {
    Mat4 world;                 // full 3D transform (2D uses z = 0 plane)
    UvRect uv;                  // top-left origin
    Vec2 size;                  // world units
    Vec2 pivot;                 // normalized like UVs: {0, 0} = the image's top-left corner
    Color tint;                 // linear
    TextureHandle texture;
    SpriteBlend blend;          // Alpha, Premultiplied, Additive, for sprite_unlit
    const MaterialInstance* material;  // null: sprite_unlit; else the material's shaders, state and parameters
    i16 layer;                  // explicit sort layer
    f32 sortDepth;              // tie-breaker inside a layer (e.g. -y for top-down games)
    bool emissive;              // not darkened by 2D lighting
};

struct FramePacket {
    std::vector<RenderView> views;
    std::vector<SpriteDrawItem> sprites;
    std::vector<TilemapChunkDrawItem> tilemapChunks;
    std::vector<MeshDrawItem> meshes;   // triangles of sprite vertices, in meshVertices and meshIndices
    DebugDrawList debug;
    std::vector<LightDrawItem> lights;  // 2D point lights, with ambient, lightScale, showLightBuffer
};
```

This keeps the renderer testable (fill a packet by hand, render with the null backend, inspect commands) and lets extraction move to another thread later.

Today the scene layer's extraction system fills the views and sprites from `scene::Camera` and `scene::SpriteRenderer` components, culling sprites whose 3D bounds miss every view's bounds, and `engine::App` renders the active scene's packet ([ECS: scenes own worlds](ecs.md#scenes-own-worlds)). The renderer itself still sees no entity: the layer check keeps ECS types out of it.

## Frame structure

```mermaid
flowchart LR
    A[Scene extraction<br/>fills FramePacket] --> B[beginFrame<br/>wait frame slot,<br/>reset ring buffer]
    B --> C[Prepare<br/>cull, sort, build batches,<br/>upload vertices + UBOs]
    C --> D[Pass: Scene2D<br/>per view → scene color + depth]
    D --> E[Pass: Debug<br/>lines/shapes over scene]
    E --> P[Post-processing<br/>bloom, grade, vignette]
    P --> F[Pass: Composite<br/>scale scene target to swapchain]
    F --> G[submit + present<br/>endFrame]
```

- `Renderer::render(const FramePacket&, const FrameTarget& output, rhi::CommandList&)` records the frame into a command list it is given: `engine::App` owns `beginFrame()`, submission and present, so the renderer records between them. It (re)creates the scene target if the output changed ([render targets](#render-targets)), starts the frame's upload memory, uploads each view's `CameraData`, runs the passes, the frame's [post-processing](#post-processing), then its own composite pass, which writes `output`, then the **overlay passes** (`addOverlayPass()`, #296): passes that only declare `Output` and draw over the composited frame, unscaled by the scene target, such as the debug UI's `ImGuiPass`. Overlays also run when the scene target could not be created. Views are sorted by `order` (stable).
- `Renderer::renderOverlays(const FrameTarget& output, rhi::CommandList&)` (#298) records only the overlay passes into `output`, over what it holds, for a frame drawn some other way: the App draws its debug UI with an overlay-only renderer of its own after the game's render callback or the scene renderer. It starts the frame's upload memory like `render()`, so a renderer gets one of the two calls per frame.
- **Upload ring** (`UploadRing`): one persistently mapped `Upload` buffer (`Uniform | Vertex | Index | CopySrc`) with a partition of `RendererConfig::uploadBytesPerFrame` (default 4 MiB, rounded up to 256) per frame slot. `beginFrame()` takes `Device::frameSlot()` and empties that partition, which the GPU no longer reads once the device's `beginFrame()` has waited for the slot; `allocate(size, alignment)` sub-allocates from it. It asserts when the partition is full and when the device has moved to another slot without the ring's `beginFrame()`, which would write into data still in flight.
- **Frame bind group** (set 0, `rhi::kFrameGroup`): one group over the whole ring with the view's `CameraData` (288 bytes, std140) as a uniform buffer with a dynamic offset. `PassContext::bindView(cmd, view)` binds it with the view's offset; pipelines of passes put `Renderer::frameGroupLayout()` at set 0.
- **Frame context** per frame slot (`kMaxFramesInFlight = 2`): an upload ring buffer partition, the frame's view uniform data, transient bind groups. Reset in `beginFrame()` after the RHI fence for that slot completes.
- **Passes** implement a small interface:

  ```cpp
  class RenderPass {
  public:
      virtual ~RenderPass() = default;
      virtual std::string_view name() const = 0;
      virtual void declare(PassBuilder& builder) = 0;  // reads/writes of named targets
      virtual void execute(PassContext& ctx, rhi::CommandList& cmd) = 0;
  };
  ```

  In v1 passes run in the order they were added and `declare()` is used only for validation and debug labeling: `PassBuilder::reads()` / `writes()` take a `PassResource` (`SceneColor`: the scene target with its depth, and the targets of views; `Output`: the frame's texture, written by the composite pass and then by overlay passes), and `PassContext::target(resource)` and `viewTarget(view)` assert that the running pass declared it. A future render graph uses the same declarations to order passes, alias transient targets and insert barriers, so v1 passes do not need rewriting.
- Every pass wraps its commands in `cmd.pushDebugGroup(name())` for GPU debuggers and profiling.

## Cameras

```cpp
struct Orthographic { f32 height = 10.0f; f32 nearPlane = -100.0f; f32 farPlane = 100.0f; };
struct Perspective  { f32 fovYRadians = 1.0472f; f32 nearPlane = 0.1f; f32 farPlane = 1000.0f; };

struct Camera {
    std::variant<Orthographic, Perspective> projection = Orthographic{};
    Rect viewport{.position = Vec2{0.0F}, .size = Vec2{1.0F}};  // normalized, top-left origin
    i32 order = 0;
    Color clearColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    RenderTargetHandle target{};  // null: the main scene target
};
```

`<teserra/renderer/camera.hpp>` builds a view from a camera and its world transform: `projectionMatrix(camera, aspect)`, `cameraData(camera, world, targetSize, time)` and `renderView(camera, world, targetSize, time)` (camera data plus order and clear color, for the `FramePacket`). `worldToScreen(cameraData, point)` and `screenToWorld(cameraData, pixel, depth)` convert between world points and viewport pixels (top-left origin, depth `[0, 1]`) through `viewProjection` and its inverse, for either projection.

- The view matrix comes from the camera's world transform (`inverse(world)`); the projection from the variant and the target's aspect ratio. Matrices follow [ADR-0024](../adr/0024-coordinate-conventions.md): right-handed, depth `[0, 1]`.
- `CameraData` (std140-compatible, set 0, binding 0, 288 bytes): `view`, `projection`, `viewProjection`, `inverseViewProjection`, `position`, `viewportSize`, `time`. `static_assert`s on size and offsets mirror the shader-side block, which engine shaders include from `engine/renderer/shaders/teserra/camera.glsl` (`#include <teserra/camera.glsl>`); a test compiles a shader with it and compares the reflected std140 size with `sizeof(CameraData)`.
- 2D helpers: `Camera2D { position, zoom, pixelsPerUnit, pixelSnap }` makes an orthographic camera (`camera(viewportSize)`, `world()`) whose height is `viewportSize.y / (pixelsPerUnit * zoom)`, so each texel of art drawn at `pixelsPerUnit` shows as `zoom` screen pixels. `pan(delta)`, `zoomAt(factor, cursor, viewportSize)` (the world point under the cursor stays put), `screenToWorld` / `worldToScreen`, and `pixelSnap`, which rounds the view position to whole screen pixels so pixel art does not shimmer while the camera moves.
- Perspective is part of v1 **and covered by a unit test** (projection of known points, depth range) so 3D work starts from a verified camera.

## Sprite batcher

Goal: draw tens of thousands of sprites with few draw calls and **zero heap allocations per frame** after warm-up.

1. **Sort.** Each `SpriteDrawItem` gets a 64-bit sort key (`spriteSortKey()`): `layer (16 bits, biased so negative layers come first) | sortDepth quantized (24 bits, through the float's order-preserving bit pattern) | batch id (24 bits: texture slot index and blend)`. `SpriteBatcher::prepare()` sorts (key, index) pairs in reused arrays with a stable LSD radix sort (#561: 8-bit digits, all counted in one pass, digits every key shares skipped), so equal keys keep their input order and frames do not flicker. With 2D lighting, emissive sprites then move after the others in one stable pass; the flag travels with the key, so the sort never reads the sprites. 10 000 sprites sort and batch in 0.26 ms ([benchmarks](../../benchmarks/README.md#sprite-batcher-renderersprite_batcher_benchcpp)). Transparent sprites are drawn back-to-front by construction; the depth attachment exists (3D readiness) but sprite materials default to depth test off, depth write off.
2. **Batch.** Consecutive items with the same material instance and texture form a batch. A batch breaks when either changes or when the vertex budget of a batch is reached.
3. **Expand.** For each sprite, `SpriteBatcher::writeVertices()` writes four `SpriteVertex`es in draw order directly into the frame's upload ring buffer: `position: Float3`, `uv: Float2`, `color: Unorm8x4`, `flash: Unorm8x4` (28 bytes; `kSpriteVertexBuffer` and `kSpriteVertexAttributes` describe it as RHI data). The corners go top-left, bottom-left, bottom-right, top-right, counter-clockwise with +Y up for the index pattern `0 1 2, 0 2 3`. Positions are transformed on the CPU from the full 3D world matrix: the quad lies in the local z = 0 plane, so each sprite's two world axes and top-left corner are computed once and each corner is two multiply-adds (#559; 10 000 sprites take 0.34 ms, [benchmarks](../../benchmarks/README.md#sprite-batcher-renderersprite_batcher_benchcpp)). The tint and the flash are stored as linear bytes. The **flash** (#429, `SpriteDrawItem::flash`) takes the sprite's color toward `flash.rgb` by `flash.a`, keeping its alpha, so a hit can turn a sprite white, which a multiplying tint cannot; premultiplied sprites have their own fragment shader that multiplies the flash color by alpha. Amount 0 draws exactly what the tint alone would. `SpriteBatch { texture, blend, firstSprite, spriteCount }` gives each draw's first vertex as `firstSprite * 4`.
4. **Draw.** A static index buffer holds the quad pattern for the maximum batch size (16-bit indices, 16 383 quads per batch). Each batch is one `drawIndexed` with a vertex offset.

`SpritePass` (`<teserra/renderer/sprite_pass.hpp>`, `SpritePass::create(device, renderer.frameGroupLayout(), {filter})`) does all four with the built-in `sprite_unlit` material (texture × tint; shaders embedded in `teserra_renderer`). It declares `writes(SceneColor)` and starts one render pass for each run of views with the same target; the first pass into a target clears its color to the view's clear color and its depth to 1, and the scene target is cleared even when no view renders into it. For every view it sets the viewport and scissor from `RenderView::viewport`, binds the view's camera (set 0), the frame's vertices from one ring allocation and the static index buffer, then per batch binds the pipeline only when the blend mode changes and the texture's material group (set 2) only when the texture changes. Sprites and chunks whose texture is the target being drawn are left out of it (a texture is never sampled while it is rendered into). Pipelines (per target layout and blend mode) and one bind group per texture are created on first use and kept, so a steady-state frame creates no GPU objects; `forgetTexture()` drops a texture's group before the texture is destroyed. `stats()` reports sprites, batches and draw calls of the last frame. `examples/sprite_stress` draws 1 000 or 10 000 sprites with 16 textures in 16 draws.

The vertex layout is declared as an RHI `VertexLayout`, never hard-coded in the RHI. CPU expansion is the simplest correct approach; **instanced** sprites (per-instance data + vertex pulling) are a benchmark-driven optimization in the backlog.

## Tilemaps

Tilemaps are rendered as **chunks** (e.g. 32×32 tiles). Each chunk owns a static vertex buffer built once and rebuilt only when tiles in that chunk change. Chunks are culled against the view's bounds and drawn with the tileset's material. Details of the data model live with the scene layer; the renderer only sees `TilemapChunkDrawItem {world, vertexBuffer, indexCount, material, layer}`.

The data model (`<teserra/scene/tilemap.hpp>`, #88):

- A `Tilemap` component has a `tileSize` in world units and `layers`, drawn in order. Tile (x, y) covers `[x, x + 1) × [y, y + 1)` times `tileSize` in the entity's local space, +Y up (ADR-0024); Tiled's row-down maps are flipped by the importer.
- <a id="tile-orientations"></a>**Orientations** (ADR-0041, #588). `Tilemap::grid` (`TileGrid`) lays the cells out as squares (`Orthogonal`, the default), diamonds (`Isometric`), diamonds in staggered rows or columns (`Staggered`) or hexagons (`Hexagonal`, with `hexSideLength`); `staggerAxis` and `staggerIndex` say which rows or columns are moved by half a tile. Every cell has a box of `tileSize`: `tileBox()` places it, `tileCenter()` is its middle and `tileCoordAt()` finds the cell under a point (the diamond it is in, or the nearest hexagon center). A tile's art is drawn in `tileArtBox()`: `artSize` (0 = the box) from the bottom-left of the box, moved by `artOffset`, so a tree taller than its diamond reaches over the cells behind it, as in Tiled. Point queries (`worldToTile()`, `tileAt()`, `tileCenter()`, `tileBounds()`) work on every grid; box queries, the tile sweep and `navGridFromTiles()` assert an orthogonal map.
- A `TilemapLayer` stores `TileId`s (`u32`; 0 = `kNoTile`, n = tile n - 1 of the tileset, Tiled's gid; the top three bits are [flip flags](#tile-flips)) in 32×32 `TilemapChunk`s in a hash map keyed by chunk coordinate (`chunkOf()`, floor division, so negative coordinates work). Chunks without tiles are never allocated; a chunk emptied by edits stays allocated so the renderer sees the change.
- <a id="tile-flips"></a>**Tile flips** (#750). The top three bits of a `TileId` are flags, the same bits Tiled uses in a gid: `kTileFlipX` (mirrored left to right), `kTileFlipY` (top to bottom) and `kTileFlipDiagonal` (turned over the diagonal from the top-left corner to the bottom-right one, before the mirrors; a quarter turn clockwise is `kTileFlipDiagonal | kTileFlipX`). `tileIndex(id)` is the tile without them. The tileset's `contains()`, `uv()`, `properties()` and `isSolid()` read the index, so a flipped tile is as solid as its tile; the chunk mesh turns the corners' UVs with `tileArtCorner()`, so a flip costs nothing per frame; and a Tiled map keeps the flags of its gids (only the rotation bit of hexagonal maps is refused). A game that compares ids itself (a terrain, a pickup) compares `tileIndex()`es when the flags do not matter.
- <a id="animated-tiles"></a>**Animated tiles** (#757). `TileProperties::animation` is a list of `TileFrame {tile, seconds}`: the tile shows the frame of the scene's game time and starts over after the last (water, a torch). `Tileset::shown(tile, seconds)` is the tile to draw (with the flip flags of the tile), `isAnimated()` and `hasAnimations()` say what moves, and `animationPhase(seconds)` is a number that changes whenever any animated tile shows another frame. A chunk with an animated tile is built with that phase in its tag (`ChunkMesh::animated`), so extraction rebuilds it when a frame changes, a few times a second, and a chunk without one is never rebuilt for it, nor is any chunk of a tileset without animations. A tile in a layer, its solidity and its other properties stay those of the tile itself. A frame of a tile the set does not have or of no time is left out. Tiled's `animation` is read (milliseconds become seconds) and becomes the tile's frames.
- `setTile()` marks a chunk `dirty` only when a value changes; extraction rebuilds dirty chunks and calls `clearDirty()`.
- A `Tileset` (with the renderer) is a `SpriteSheet` plus per-tile `TileProperties` (`solid`, `shape`, `oneWay`); tiles without properties get the defaults.
- Gameplay asks the map through a `TilemapQuery` (`<teserra/scene/tile_queries.hpp>`, #91): the map plus its entity's world matrix. `tileAt(layer, worldPos)` reads the tile under a point; `tilesOverlapping(layer, box, f)` visits the tiles whose inside a world box overlaps, chunk by chunk, with a callback, so queries never allocate. A box that only touches a tile's edge does not reach it, so a body resting on the ground does not overlap it. `isSolidAt()` and `overlapsSolid()` combine a query with a `Tileset`'s `solid` property.

Rendering (#89):

- An entity with a `Tilemap`, a `scene::TilemapRenderer` (the `Tileset`, tint, blend, `layer` and `layerSpacing`, `visible`) and a `GlobalTransform` is drawn. Tilemap layer i draws at sprite layer `layer + i * layerSpacing`; a spacing above 1 leaves sprite layers between tile layers.
- **Chunk meshes** live in a `renderer::ChunkMeshCache`, which the App owns and hands to the active scene's `RenderExtraction` (`chunkMeshes`). Each mesh is a GPU-only vertex buffer of `SpriteVertex` quads in world space, keyed by `ChunkMeshKey {scope (the world), owner (the entity), layer, chunk}`, and reused while it is large enough.
- **Extraction** visits the chunks of each layer. A chunk whose world `Aabb` (`chunkBounds(coord, map, world)`, the cells' boxes and their art) misses every view is culled (`culledChunks`) and keeps its dirty flag. A visible chunk is rebuilt when it is dirty, missing from the cache, moved (its world matrix changed), or drawn differently (tileset, texture, tint, tile size, grid, art size or offset). Rebuilt chunks are counted in `builtChunks`. A steady-state frame builds nothing and allocates nothing.
- Meshes unused for 300 frames are evicted (the tilemap went away or has been out of view); extraction rebuilds whatever it does not find.
- **Back to front** (ADR-0041). A mesh holds its tiles from the top row down and each row left to right, and the chunks of a layer are drawn in the same order (`RenderExtraction::chunkOrder`, `ExtractedChunk`s), so art that reaches over other cells covers the cells behind it. On staggered and hexagonal grids a chunk's rows interleave with those of its neighbors, so the chunks of a row of chunks draw row by row: one item per chunk and row of tiles, and rows that follow each other in one mesh merge into one item. The mesh is still built once.
- **Drawing:** `TilemapChunkDrawItem {vertexBuffer, firstQuad, quadCount, texture, blend, layer, sortDepth}`: `firstQuad` is where the item starts in the mesh, so one mesh can draw in parts. The sprite pass draws chunks with the `sprite_unlit` material and the sprite quad index buffer. Chunks are ordered by `drawOrderKey(layer, sortDepth)` and each draws before the first sprite whose key is not lower than its own, splitting a sprite batch where needed. A chunk's `sortDepth` is minus infinity unless it is part of a [y-sorted layer](#y-sorting), so it draws before every sprite of its layer. Chunks of equal keys keep the packet's order. Chunks sample their texture with `SpritePassConfig::tilemapFilter` (nearest by default).
- <a id="y-sorting"></a>**Y-sorting** (#587). Top-down and isometric games draw what is lower on the screen over what is behind it. `scene::YSort {offset}` on an entity replaces the `sortDepth` of its `SpriteRenderer` and `SkinnedMeshRenderer` in the packet by `ySortDepth(y + offset)`, minus its world height, so a character in front draws over one behind it; `offset` moves the point that sorts up from the entity's position (minus half the height for a sprite whose pivot is its center). `TilemapRenderer::ySortLayers` sorts tilemap layers the same way, bit i for layer i: extraction puts each row of tiles of such a layer in the packet as its own part (the runs of a chunk's draw order whose boxes share a bottom edge), at the depth of that edge in the world, so a tree's trunk row hides a character whose feet are above it and is hidden by one whose feet are below it, while sprites and rows of the same sprite layer sort together. The mesh is still built once, and the parts are only `firstQuad` and `quadCount` into it. The sprite pass orders the parts of every chunk by depth, so neighboring chunks' rows interleave by themselves; equal depths keep the chunks' back-to-front order. A turned map takes each row's depth from its first tile. Only the frame packet changes.
- **No seams:** corners come from integer tile coordinates, so neighboring quads share their edges exactly. UVs are pulled in by 1/64 of a texel, so nearest sampling never reaches the next tile of the sheet.
- Vertices are in world space because `sprite_unlit` has no model matrix. A map that moves rebuilds its visible chunks (counted, and fine for static maps); per-draw model matrices (set 3) are future work.

Terrains (`<teserra/scene/terrain.hpp>`, #712, part of #587): autotiling, so an artist paints an area and the edge and corner tiles place themselves. A `Terrain` is a table from the mask of a cell's neighbors to a tile id, in the two common sizes: `Terrain::edges(tiles16)` (the four sides, indexed bit 0 north, 1 east, 2 south, 3 west; y is up) and `Terrain::blob(tiles47)` (the eight neighbors, in the order of `blobMasks()`, the 47 masks whose corners are backed by both of their sides; a corner with only one side set is dropped, which is what makes 256 neighborhoods 47 tiles). A cell belongs to a terrain when its tile is one of the terrain's tiles, so a layer holds no extra data and other tiles (a rock) are neighbors that do not count and are never replaced. `paintTerrain(layer, terrain, cell)` makes the cell terrain and retiles it and its eight neighbors, `eraseTerrain()` empties it and the neighbors close their edges, `retileTerrain()` and `retileTerrainArea()` fix tiles that were set in bulk, and `terrainNeighbors()` gives the mask. Portable like the tilemap. The rule format of #587 is code for now; a terrain as an asset file, animated tiles, and shapes are the next slices.

Wang sets (`<teserra/scene/terrain_wang.hpp>`, #729, part of #588): an artist's autotiling rule in Tiled becomes a `Terrain`. The Tiled loader reads the `wangsets` of a tileset (`TiledWangSet`: name, type edge, corner or mixed, the number of colors and the tiles with their `wangid`, the eight positions round a tile from the top, each 0 or a color; a bad set is refused naming the tileset, the set and the tile). `terrainFromWangSet(tileset, set, color)` builds the terrain of one color: an `edge` set becomes `Terrain::edges` and a `mixed` set `Terrain::blob`, each tile counting the positions that hold the color as the neighbors it wants, with global tile ids (`firstGid` plus the tile id); a tile that uses other colors as well is part of neither terrain, and the tile with no color is shared. A corner set is refused as not supported yet (its tiles are chosen by the corners of a cell, not by the cells round it), and a set with no tile for some combination errors naming it (`no tile with color 1 at: top, right, bottom`).

## Meshes

A mesh is a list of triangles drawn like a sprite (#589, [ADR-0038](../adr/0038-skeletal-animation-gltf.md#drawing)): the parts of a skinned character, which the scene layer moves on the CPU each frame ([skinning](ecs.md#skinning)), and lines, polygons and trails ([shapes](ecs.md#shapes), #591). The frame packet holds the vertices of every mesh in `meshVertices` (`SpriteVertex`, in world space, as the batcher writes them) and their indices in `meshIndices` (`u32`, three per triangle, counted from the mesh's first vertex), and a `MeshDrawItem {firstVertex, vertexCount, firstIndex, indexCount, texture, blend, layer, sortDepth}` for each mesh.

- **Order:** a mesh sorts with the sprites by `drawOrderKey(layer, sortDepth)`, the layer and depth half of the sprite sort key. It draws before the first sprite whose key is not lower than its own, so it goes under the sprites of its own layer and depth, splitting their batch where needed, and after the tilemap chunks of its layer. Meshes with equal keys keep the packet's order.
- **Drawing:** the sprite pass uploads the vertices and indices that the meshes use once per frame, into the upload ring, and draws each mesh with one indexed draw, with `sprite_unlit`, the sprite sampler and the mesh's blend: no new shader, vertex layout or pipeline. Meshes are lit like sprites and are left out of a target they show, as sprites are. The pass binds the index buffer of the quads again only after a mesh, and a mesh's vertices only when the buffer or offset changes. A steady-state frame allocates nothing.
- **Stats:** `SpritePassStats::meshes` counts the packet's meshes with triangles; their draws count in `drawCalls`.

## Materials, shaders and uniforms

- A **Shader** asset (`renderer::Shader`, #81) is one compiled stage: the shader module of a `.tshader` blob and its stage; the blob carries the reflection. A material names its vertex and fragment shaders.
- A **Material** = shader + pipeline state template (blend mode, depth test/write, cull mode) + parameter block layout (derived from reflection of set 2) + default values.
- A **MaterialInstance** = material + parameter values + textures. It owns one parameter uniform buffer region and a bind group for set 2. Changing a parameter marks it dirty; the buffer is rewritten during prepare.
- **Pipelines are created lazily** and cached by `(material pipeline state, vertex layout, render target layout)`. Pipeline creation is never on the per-sprite path; a frame that creates a pipeline logs it at `Debug` level so warm-up issues are visible.
- **Uniform data** is uploaded through buffers only: per-frame (set 0), per-material (set 2), per-draw via dynamic offsets into the ring buffer (set 3). C++ mirror structs use explicit `alignas` and `static_assert` against reflection sizes.
- Built-in materials in v1: `sprite_unlit` (texture × tint, blend modes alpha / premultiplied / additive), `debug_lines`, `composite`.

**Today** (#97, `<teserra/renderer/material.hpp>`, `<teserra/renderer/pipeline_cache.hpp>`):

- **Reflection:** `.tshader` blobs carry the members of every uniform block (name, std140 offset, size, scalar type, rows, columns, array size; [rhi.md](rhi.md#tshader-blobs)), and `renderer::Shader` assets keep their blob's reflection.
- **`MaterialLayout::fromReflection()`** merges set 2 of the vertex and fragment shaders: at most one uniform block (the parameter block; its members are the `MaterialParameter`s) and any sampled textures (`MaterialTextureSlot`s, sorted by binding). Two blocks, storage buffers, or stages that disagree about a binding are errors. Other sets are not the material's.
- **`Material`** = the two `Shader` assets (kept loaded) + `MaterialState {blend (BlendMode: opaque, alpha, premultiplied, additive), depthTest, depthWrite, cullMode}` + the layout + default parameter bytes and textures, the bind group layout of set 2 and a sampler (`filter`) for its textures. It knows nothing about sprites (3D readiness #7). `id()` is unique among live materials.
- **`MaterialInstance`** (`MaterialInstance::create(device, materialAsset)`) copies the defaults, owns a GPU-only uniform buffer for the block and the bind group of set 2. `set(name, value)` takes `f32`, `i32`, `u32`, `Vec2`/`3`/`4`, `Color` or `Mat4` and checks the type against the reflection; it marks the block dirty, and `flush()` (called by passes before drawing) writes it with `writeBuffer()`, which the device orders before the frame's draws. `setTexture(name, asset)` recreates the group (the old one is destroyed after the frames in flight). An instance with a slot without a texture has no group and is not drawn.
- **Files:** `MaterialLoader` reads `*.tmat` (`vertex`, `fragment`, `blend`, `depthTest`, `depthWrite`, `cull`, `filter`, `parameters`, `textures`; paths relative to the file, loaded as dependencies) and `MaterialInstanceLoader` reads `*.tmatinst` (`material`, `parameters`, `textures` over the material's defaults). `registerAssetLoaders()` registers both. Loaded instances are read-only (`Asset::get()` is const); games create instances in code to change them. There is no fallback material: a failed load gives an asset that is not ready.
- **`PipelineCache`** keeps pipelines keyed by `(shaders, pipeline layout, MaterialState, vertex layout, target formats)`, creates them on first use with a `Debug` log line, and `forget(shader)` destroys those of a shader.

### Sprite materials

A sprite with `SpriteDrawItem::material` (`scene::SpriteRenderer::material`) draws with that instance instead of `sprite_unlit`. The sprite pass sets the frame's camera at set 0, the instance's group at set 2, and the sprite's texture at **set 3, binding 0** (`layout(set = 3, binding = 0) uniform sampler2D spriteTexture;`, the pass's `drawGroupLayout()`, sampled with the sprite filter). The material's vertex shader reads `SpriteVertex` (position, uv, color, and the flash at location 3 if it wants to apply it). Pipeline layouts (one per material group layout) and pipelines come from the pass's cache, so a steady-state frame creates nothing. Batches break where the instance changes; the sort key's batch id has 6 bits from the instance to keep sprites of one instance together. `SpritePass::forgetMaterial()` drops a material's pipelines before it unloads. Tilemap chunks keep `sprite_unlit` for now.

## Render targets

- `RenderTarget` = color texture(s) + optional depth texture + size + formats, owned by the renderer and referenced by `RenderTargetHandle`.
- Size policies: **match swapchain** (default) or **fixed resolution** (pixel-art games render at e.g. 320×180 and the composite pass scales by the largest integer factor, letterboxing the rest).
- The main scene target always has a depth attachment (`Depth32Float`), even though v1 2D materials rarely use it.

**Today** (#95, `<teserra/renderer/render_target.hpp>`):

- **The scene target** belongs to the renderer: a color texture (`RenderTarget | Sampled`) in the output's format (`Rgba16Float` with [`hdr`](#post-processing)), so the composite copies one to one and passes need one pipeline per format, and a `Depth32Float` texture. `RendererConfig::scene` (`SceneTargetConfig {resolution, letterboxColor, stretch, hdr, toneMapping}`; `AppConfig::sceneTarget` in the App) gives its size: `{0, 0}` matches the output, anything else is fixed. `render()` recreates it when the output's size or format changes, or after `setSceneTarget()`; `device.destroy()` keeps the old textures (and the composite's old bind group) until the frames in flight that used them are done, which the null device's `pendingDestructionCount()` lets tests verify. `sceneSize(outputSize)` is what cameras of the scene see; the App passes it to extraction as `RenderExtraction::targetSize`.
- **The composite pass** is internal and always last: it clears the output to the letterbox color, sets the viewport to `compositeRect(sceneSize, outputSize)` and draws one triangle sampling the scene target with a nearest sampler. `compositeRect(sceneSize, outputSize, mode)` fits a scene of a fixed resolution as `SceneTargetConfig::stretch` (`StretchMode`) says (#615), centered on whole pixels: **`Integer`** (the default) takes the largest whole factor that fits, so every art pixel stays a square block of the same size, and scales an output smaller than the scene down to fit; **`Fit`** takes the largest scale that keeps the aspect ratio, with bars on one axis (a scale that is not whole, so with the nearest sampler some texels are a pixel wider than others); **`Fill`** takes the smallest scale that covers the output, cropping the scene on one axis (the rectangle reaches beyond the output, and the pass clips its scissor to it); **`Stretch`** fills the output whatever the aspect ratio. None of them changes anything while the scene target matches the output (`resolution` {0, 0}). `Renderer::setSceneTarget()`, `App::setStretchMode()` and the console's `render.stretch` (`integer`, `fit`, `fill` or `stretch`, also `--set render.stretch=fit`) change the mode while the game runs, from the next frame. `outputToScene(rect, pixel)` maps the mouse back to scene pixels, with a different scale on each axis for `Stretch` (`CompositeRect::axisScale()`). It is the only place where presentation scaling happens. Every mode has a snapshot (`stretch_integer`, `stretch_fit`, `stretch_fill`, `stretch_stretch`).
- **Camera targets:** `Renderer::createRenderTarget({size, colorFormat, depthFormat})` returns a `RenderTargetHandle`; `renderTarget(handle)` gives its `FrameTarget`, whose color texture sprites can show (minimaps). A camera with `Camera::target` renders into it; `RenderView::target` carries it, extraction sizes the view from `RenderExtraction::renderer`, and cameras of destroyed targets are left out. The renderer drops views of destroyed targets (asserted). Views render in `order`, so the camera of a target renders before the views that show it by having a lower order.
- **Synchronization:** render to a target, then sample it in a later render pass, is ordered by the RHI; the renderer records no barrier (Vulkan readiness). An OpenGL test reads back a scaled frame to check crisp edges and the letterbox.
- `examples/pixel_perfect` renders at 320×180 with nearest sprite filtering (`AppConfig::spritePass`), draws on whole art pixels with `scene::PixelSnap` while the hero moves exactly, follows the hero with a child camera, and shows a minimap from a second camera; F2 switches to the window's resolution, and F3 goes through the four stretch modes.

## Debug draw

Immediate-mode API available to systems through the frame context:

```cpp
debug.line(Vec3 a, Vec3 b, Color c);
debug.rect(const Rect& r, Color c, f32 z = 0.0f);
debug.circle(Vec3 center, f32 radius, Color c, u32 segments = 32);
debug.cross(Vec3 p, f32 size, Color c);
```

Shapes accumulate in a `DebugDrawList` (line vertices in 3D) and are drawn in the debug pass with an option for depth testing. Debug draw can be disabled at runtime and compiled out with `TESERRA_WITH_DEBUG_DRAW=OFF`.

**Today** (#96):

- **The list:** `renderer::DebugDrawList` (`<teserra/renderer/debug_draw.hpp>`) has `line`, `rect` (from `position` to `position + size` in world units, +Y up, at height `z`), `circle` (in the plane of its center), `cross` (three axes) and `box` (an `Aabb`'s twelve edges). All points are `Vec3` (3D readiness #2). Vertices are `DebugVertex {Vec3 position; RGBA bytes}`, two per line. `clear()` keeps the memory, so a steady-state frame allocates nothing.
- **Toggles:** `setEnabled(false)` ignores shapes at runtime (the tilemap example binds it to F1). `TESERRA_WITH_DEBUG_DRAW=OFF` makes every call an empty inline function (`kDebugDrawCompiled`).
- **Systems** draw through the scene's `renderer::DebugDrawList` resource (`.writesResource<renderer::DebugDrawList>()`). The ECS cannot see renderer types, so a resource stands in for the frame context. Extraction appends the list's lines to `FramePacket::debugLines` and clears the list: lines last one frame, and a frame without a target drops them.
- **The pass:** `renderer::DebugPass`, added by the App after the sprite pass, loads the scene color and draws the lines with the built-in `debug_lines` material (`LineList`, alpha blending): one upload and one draw per view. A frame without lines records nothing.
- **Targets:** the pass loads each view's target, color and depth, one render pass per run of views with the same target, with pipelines per target layout.
- **Not yet:** depth testing. Scene targets have a depth attachment since #95, but nothing in 2D writes depth yet, so the option waits for a material that does.

## Text

Text follows [ADR-0031](../adr/0031-text-msdf-fonts.md): fonts are MSDF glyph atlases made at build time (or bitmap fonts for pixel art), laid out on the CPU and drawn as glyph quads.

- **`renderer::FontData`** (`<teserra/renderer/font_data.hpp>`, #379): the font as data, independent of the GPU. Metrics in ems (ascender, descender, line height), glyphs sorted by code point (advance, quad around the pen, atlas UVs), kerning pairs, and the RGBA8 atlas. `write()` / `read()` are the `.tfont` binary format the font tool produces.
- **`renderer::layoutText()`** (`<teserra/renderer/text_layout.hpp>`): UTF-8 in (invalid bytes become U+FFFD), positioned quads out, in the units of the text's size per em: kerning, `\n`, word wrap at a width (at the last space, or inside a word longer than a line), left / center / right alignment in the block's width, and the font's fallback glyph (U+FFFD or `?`) for missing code points. The block's origin is the top-left corner of its first line, y up. A reused `TextLayout` allocates nothing. No shaping.
- **`renderer::Font`** (`<teserra/renderer/font.hpp>`, #381): a loaded font (`FontLoader`, `.tfont`): its data without the texels, its atlas as a texture asset (`Rgba8Unorm` for MSDF, `Rgba8Srgb` for bitmap fonts) and a `MaterialInstance` of the shared text material of its kind (`engine://materials/text_msdf`: the sprite vertex shader and `text_msdf.frag`, median + `fwidth` screen-pixel range, alpha blended, the atlas sampled with the material's own linear sampler so a game's nearest sprite filter doesn't break text). `setOutline(color, width)` changes the instance's outline for every text of the font.
- **Font fallback chains** (#690): `layoutText()` also takes a list of `FontData` and draws each code point with the first font that has it, so one string shows Latin, Cyrillic and CJK from three fonts: the first font sets the lines (ascender, line height), each glyph moves the pen by its own font's advance, kerning applies inside one font only, and `PositionedGlyph::font` says which font drew a glyph. A code point no font has is drawn as the fallback glyph of the first font that has one and listed once in `TextLayout::missing`. On the GPU side `Font::setFallbacks({cjk, cyrillic})` gives a font its fallbacks (and theirs after them, up to `Font::kMaxChain` fonts, each once, the ones that are not loaded yet skipped), every `Text` of that font follows them (the `DefaultFont` too), and extraction draws each glyph with the atlas and material of the font it came from, so a line that mixes fonts is a few batches, not one. The first time a character is missing from a whole chain, `Font::reportMissingGlyph()` logs a warning with the font and the code point, once per font and character.
- **Bitmap fonts** (`<teserra/renderer/bitmap_font.hpp>`, #382): a BMFont text file (`.fnt`) and its page image (read from the `.fnt`'s directory) load as a `Font` of kind Bitmap through `BitmapFontLoader`, in ems of the font's `info size` pixels. They draw with `engine://materials/text_bitmap` (the atlas color times the tint, nearest sampling, `Rgba8Srgb`), so a size of `info size / pixelsPerUnit` world units per em puts each glyph texel on one art pixel. One page per font.
- **Text draws as sprites.** Extraction turns each visible `scene::Text` (font, string, size in world units per em, color, alignment, wrap width, line spacing, pivot, layer, sort depth) into one `SpriteDrawItem` per glyph with the font's atlas and material instance. Text therefore sorts with sprites by layer, batches like sprite materials, and shows in every camera and render target. A text is culled as one block. Texts without a font use the `scene::DefaultFont` resource, which the App fills with its embedded font (`App::defaultFont()`).

## Sprite animation

`scene::SpriteAnimation` (#416) flips its entity's `SpriteRenderer` through frames of a `SpriteSheet` asset: `frames` (region indices; empty plays every region, `framesNamed(sheet, "walk")` picks them by name), `fps`, `speed`, and a mode: loop, once (stops on the last frame and sends `AnimationFinished`) or ping-pong. Or it plays a `renderer::AnimationClip` asset (`clip`, #437, [animation clips](assets.md#animation-clips)): sheet, frames, per-frame durations, rate and mode then come from the clip and are read every frame, so a hot-reloaded clip changes the running animation without restarting it. The `teserra.sprite_animation` system (PostUpdate) computes the frame from the time played (`animationFrame()`, a pure function) and writes the sprite's texture, UVs and, unless `setSize` is false, its size; `play()` starts over. It is plain CPU work on the components before extraction, so animated sprites batch like any other. 10,000 take about 0.2 ms a frame in Release on Desktop A; steady state allocates nothing.

## Particles

`scene::ParticleEmitter` (#408) spawns particles at its entity: a rate and one-off `burst(n)`s, lifetime, speed and the cone they leave in (`direction`, `spread`), a spawn box, gravity and drag, size and color interpolated over life, a texture, a blend mode (additive by default) and a layer. Particles live in the world by default, so they stay where they were emitted when the emitter moves; `localSpace` keeps them in the emitter's space instead.

- **Turning, sway and wind** (#457): particles spawn at `startAngle` and turn at `angularVelocity` (each plus or minus a jitter); `swayAmplitude` and `swayFrequency` swing them along x, each from a random point of the swing; the `scene::Wind` resource (units a second) carries world-space particles by their `windInfluence`; `snapToPixels` draws them on the `PixelSnap` grid.
- **Attractors** (#595): a `scene::ParticleAttractor` on an entity pulls the world-space particles of emitters with an `attractorInfluence` (0 by default, so other emitters are left alone) toward its `GlobalTransform`, with an acceleration of `strength` units a second squared at its center falling off linearly to nothing at `radius`; a negative strength pushes them away, several attractors add up, and particles closer than `absorbRadius` die, as if swallowed (a portal that drinks sparks). Local-space particles are left alone, as by the wind. Up to `kMaxParticleAttractors` (32) enabled ones act at once, and each influenced particle costs one test per attractor. Attractors are saved in scene files and show in the inspector.
- **Curves over life** (#595): `sizeOverLife`, `colorOverLife` and `speedOverLife` are keyed curves (`CurveKey`, from `<teserra/core/curve.hpp>`), each key a share of the particle's life (0 at birth, 1 at death), a value and the `Ease` to the next key. With keys, the size and color curves replace `startSize`/`endSize` and `startColor`/`endColor`; the speed curve scales how far a particle moves along its velocity each frame (gravity and drag still act on the velocity). A spark that flares and shrinks, smoke that swells late, embers that cool from white to red: data, not code. Culling sizes an emitter's box by `largestSize()`, the largest size key. Scene files save each curve as `[{"t": 0, "v": 0.1, "ease": "QuadOut"}, {"t": 1, "v": 0}]` (a color `v` as `[r, g, b, a]`), and a curve whose times go back or whose ease is unknown is skipped with a warning.
- **Sub-emitters** (#595): `subEmitters` lists other emitters, each with a `SubEmitterTrigger` (`Birth`, `Death` or `Collision`) and a `count`; when a particle of this emitter is born, dies at the end of its life or in an attractor, or hits a tile or a collider, the other emitter emits `count` particles where it was, with its own settings, cap and random sequence. A firework rocket bursts into sparks, a spark leaves a wisp of smoke, a trail follows a comet. `emitAt(position, count)` asks the same of an emitter from game code: the particles come at a place in the world, which a local-space emitter takes into its own space. What a sub-emitter sets off is emitted on the next update, so the order of the emitters does not change the result and a chain (an emitter may name itself) moves one step an update instead of looping; the cap stops it growing, and an emitter never holds more waiting places than its cap. Sub-emissions follow the accessibility share like bursts. Scene files save each one as `{"emitter": id, "trigger": "Death", "count": 40}`, leaving out one whose emitter is not in the file.
- **Collision** (#595): `collision` (`ParticleCollision`) names a tilemap and one of its layers, whose solid tiles stop particles by their shapes (the tileset of the map's `TilemapRenderer`, so slopes and one-way tiles work as they do for moving boxes), and a mask of collider layers, whose colliders from the last collision update stop them too. A particle that hits something stops on it and leaves along the surface: it keeps `bounce` of its speed into the surface, going back out, and `1 - friction` of its speed along it, and loses `lifeLost` of its lifetime (1 ends it on the spot). Sparks skitter across a floor, rain dies on a roof. Each particle stops at its first hit in an update and goes on from there in the next. The `Collision` sub-emitter trigger fires where it hit. Particles in local space never collide. The particle system moves each particle with `sweepTiles()` and `castColliders()` (see [ecs.md](ecs.md#collision)), which games can use for their own bullets. Scene files save it as `{"tilemap": id, "layer": "walls", "colliders": 2, "bounce": 0.3, ...}`, leaving the map out when it is not in the file.
- **Simulation on the CPU**, in the `teserra.particles` system (PostUpdate, after the transforms): age and move each particle, swap-remove the dead, then emit up to `maxParticles`. A per-emitter xorshift sequence (`seed`, or one derived from the entity) makes runs repeatable.
- **Drawn as sprites.** Render extraction adds one `SpriteDrawItem` per live particle, after the texts; an emitter is culled as a whole, on the box around its particles. They batch and sort with every other sprite, so no pass or pipeline of their own.
- **No allocation in steady state:** an emitter reserves storage for its cap on its first update on the CPU.
- **On the GPU** (#595, [ADR-0043](../adr/0043-gpu-particle-simulation.md), [GPU particles](#gpu-particles)): `simulation = ParticleSimulation::Gpu` (`"simulation": "Gpu"` in scene files) keeps an emitter's particles in a GPU pool. The particle system still works out the emission each update (rate, bursts and the accessibility share) and leaves it on the emitter (`gpuSpawns`, `gpuSeconds`, `gpuSeed`); the extraction hands it to the emitter's pool as a `GpuParticleDrawItem`, with the curves over life baked into 64 samples when they change. The GPU path has the emission, lifetime, speed, cone, spawn box, gravity, drag, rotation, curves, texture, blend, layer and local space. An emitter that uses anything else (`gpuParticleLimit()`: sub-emitters, collision, attractors, wind, sway, pixel snapping, emissive, or an `emitAt()` waiting) runs on the CPU and logs one warning that names it. In a scene the App does not render (tests, headless servers) every emitter runs on the CPU, without a warning, since that is expected. A GPU emitter's particles are not in `live()`, are not culled, and draw after the sprites of their layer.
- 10,000 live particles take about 20 µs to simulate and 100 µs to extract in Release on Desktop A ([benchmarks](../../benchmarks/README.md)). GPU particles run on RHI compute pipelines, opt-in per emitter with this CPU path as the default and fallback ([ADR-0043](../adr/0043-gpu-particle-simulation.md), [GPU particles](#gpu-particles)).

## GPU particles

The renderer side of [ADR-0043](../adr/0043-gpu-particle-simulation.md): particles that live in GPU memory, stepped by compute shaders and drawn with an indirect draw, so the CPU cost of an emitter is the same for ten particles or a million. A `ParticleEmitter` asks for them with `simulation = ParticleSimulation::Gpu` ([particles](#particles)); a game that fills the packet itself uses the pieces below directly.

- **A pool per emitter.** `GpuParticlePool::create(device, capacity)` (`<teserra/renderer/gpu_particles.hpp>`) makes the emitter's GPU-only storage: position and velocity, then age, lifetime, angle and spin, one `vec4` each per particle in two buffers (32 bytes a particle), a free list, two alive lists and a small state buffer with the counts and the `DrawArgs`. `maxCapacity()` is what one storage binding of 16-byte entries can see: 1,048,576 particles at the guaranteed 16 MiB. `setCurves()` gives the pool its color, size and speed over life as 64 samples (`bakeGpuParticleCurves()` samples a function of the life), which the shaders interpolate.
- **An item a frame.** `FramePacket::gpuParticles` holds a `GpuParticleDrawItem` per emitter: its pool, its `GpuParticleEmission` (spawn count, step, seed, origin and turn, and the lifetime, speed, cone, spawn box, gravity, drag and rotation ranges of `ParticleEmitter`), the world matrix of the particles' space (the identity for particles in the world), a texture, a blend and a layer.
- **Stepped before the sprites.** Before its first render pass the sprite pass records one compute pass: for each pool, an emit dispatch pops free slots and sets up the frame's spawns, an update dispatch ages and moves the live particles from one alive list into the other (the dead go back on the free list), and an arguments dispatch writes the draw's `DrawArgs`. A pool is stepped once a frame, whatever the number of items that name it.
- **Drawn by layer.** Each item is one `drawIndirect` of six vertices a live particle, which `particles.vert` places from the storage buffers, with the sprite fragment shaders. It draws after the sprites, chunks and meshes of its layer and before those of higher layers; its particles are not sorted among themselves, which additive blending hides. GPU particles are lit like the sprites under them and cannot be emissive yet.
- **A pool per emitter, kept by the App.** `GpuParticlePoolCache` makes an emitter's pool when it first runs on the GPU, keyed by its world and entity, and makes it again, empty, when `maxParticles` changes. A pool no frame used for 300 frames is destroyed. The App hands the cache to the active scene's `RenderExtraction::gpuParticles` when it renders the scene and the sprite pass draws GPU particles (`SpritePass::drawsGpuParticles()`).
- **No allocation in a steady frame:** a pool's bind groups and the pipelines are made on first use; the emission goes through the upload ring.

## 2D lighting

2D lighting (#434) darkens a scene to an ambient color and lights it back up with point lights. It is off until a game asks for it: with a white ambient and no lights, a frame is drawn exactly as without lighting.

- **Lights** are `scene::PointLight2D` components on entities with a `Transform`: color, intensity, radius, falloff, `flicker` (the share of the intensity that varies) with its rate, and `visible`. The radius is in world units before the transform's scale (the larger of x and y), so a tween of the scale pulses a light.
- **The darkness** is the `scene::AmbientLight` resource, which every `Scene` has: its color (white by default), `bufferScale` and `showBuffer`. `enabled = false` (the debug UI's Renderer window has it as **Lighting**) leaves the lights and the darkness out of extraction, so a frame is drawn without any, to compare it with a lit one (#436); the lights and the ambient color are kept.
- **Extraction** leaves out hidden lights, lights without intensity or radius, and lights whose square misses every view (`RenderExtraction::culledLights`). It folds intensity and flicker into the color and puts the rest in `FramePacket::lights` and `FramePacket::ambient`. Flicker is smooth value noise of the scene's game time, seeded by the entity, so it stops with the game and repeats between runs.
- **When it runs:** when the packet has lights or an ambient other than white (`FramePacket::lit()`).
- **The light buffer** is one `Rgba16Float` texture per view of the scene target, `bufferScale` (0.5) of the view's size, cleared to the ambient color. The sprite pass renders it before the scene's render pass, in a `Lights` debug group: every light is one instance (32 bytes) drawn as a square that adds `color × (1 − distance / radius)^falloff`.
- **Applying it:** within a view the lit sprites, tilemap chunks and meshes draw first, then one full-view multiply by the buffer (`Light apply` debug group; the target's alpha is kept), then the **emissive** sprites. `emissive` is a field of `SpriteRenderer`, `Text`, `ParticleEmitter` and `SpriteDrawItem`. Emissive sprites therefore draw above every lit one, whatever their layers: bolts, embers, glows.
- **Pixel-art lights** (#460): `AmbientLight::pixelated` draws the light buffer with one texel per art pixel (the scene's `PixelSnap` gives the size) and samples it nearest, so light falls on pixel art in squares. The buffer covers a grid fixed in the world (`renderer::pixelLightGrid()`), drawn through a camera of its own and applied as that rectangle of the world, so nothing shimmers as the camera moves, and its size stays the same while the camera only moves. `bands` gives each light's falloff that many steps and `dither` mixes neighboring steps with a Bayer 4x4 pattern that is also fixed in the world. In the packet these are `lightPixelsPerUnit` (0 = off), `lightBands` and `lightDither`. Without a `PixelSnap`, and in views that are not orthographic and facing the z = 0 plane, lights are smooth; a view wider than 4,096 texels gets texels twice as large. The pipelines are separate, so with it off a frame is drawn as before.
- **Not lit:** camera render targets (a minimap stays readable), the UI view and debug lines.
- **Limits:** no normal maps. Unless the scene target is [HDR](#post-processing), it holds at most 1 a channel, so the buffer counts as at most 1 when applied: lights reveal colors, they do not overexpose them, and lights over a white ambient change nothing visible. If the lighting pipelines cannot be created, the error is logged and frames are drawn unlit.
- **Debugging:** the debug UI's Renderer window shows the lights drawn and culled and can show the light buffer instead of applying it; the Profiler shows the GPU time of `Lights` and `Light apply` inside the sprite pass.
- **Cost** at 1080p on the reference machine: 5,000 small lights take about 0.23 ms of GPU time to render and 125 µs of CPU time to extract; applying the buffer takes about 0.02 ms ([benchmarks](../../benchmarks/README.md)). GPU time grows with the lights' area, not only their number.

### Shadows

Lights can cast shadows from outlines ([ADR-0047](../adr/0047-2d-light-shadows.md), part of #591). A **`scene::LightOccluder2D {points, closed, visible}`** is an outline in its entity's space, placed by its `GlobalTransform`: a closed polygon (a crate, a pillar) or, with `closed = false`, an open line (a wall, a fence). Every edge blocks light from both sides. A **`PointLight2D`** with **`shadows`** is blocked by them; **`shadowSoftness`** is the radius of its source in world units before the transform's scale (at most half the light's radius), 0 for hard shadows. **`AmbientLight::shadowSamples`** (1 to `kMaxShadowSamples`, 8; 4 by default) is the cost setting of soft shadows. All three are saved in scene files, as `LightOccluder2D` is.

- **Extraction** gathers the edges of every visible occluder in world units once a frame that has a light with shadows, keeps those whose bounds reach each such light's square, and builds the light's **visibility polygon** (`scene::lightVisibility()`): rays from the light to each edge end, a hair to each side of it and to the square's corners, the nearest hit of each, sorted by angle, as a fan of triangles in `FramePacket::lightAreaVertices`. A soft light is traced from `shadowSamples` points spread over its source (`scene::shadowSamplePoint()`), each a `LightAreaDrawItem` with its share of the color; where all of them see a point it gets the full light, where some do, a part: the penumbra. A light whose square no edge reaches stays a whole square in `FramePacket::lights`. The vectors are reused, so a steady frame allocates nothing.
- **Drawing:** the sprite pass draws the whole squares as one instanced draw, as before, then each area with `light2d_area.vert` (`light2d_pixel_area.vert` for pixel-art lights), which reads a world position per vertex and the light as its instance, one draw per area. The fragment shaders, the blending and the apply are the same, so a light with shadows fades as one without, and lights without shadows draw exactly as before. `SpritePassStats::lights` counts the squares and the areas.
- **Pixel art:** the triangles rasterize into the pixel-art buffer at one texel per art pixel, so a shadow's edge falls in the same squares as the light.
- **Caster sprites:** an occluder is in its own shadow beyond its near edges, so the side of a crate away from the light is dark, as a top-down wall should be. To keep a caster lit, draw it `emissive`, or put its outline a little inside its sprite.
- **Cost:** for each light with shadows and each sample, two to three rays per edge end in reach, each tested against the edges in reach. The acceptance scene of #591 (50 boxed occluders, 8 soft lights at 4 samples) is a test of the extraction; shadows from tilemap layers and a debug view of the polygon are follow-up work.

## Post-processing

Effects over the main scene target (#435), run between the scene's passes and the composite. All are off by default, and a frame without them records what it did before they existed: no extra pass, texture or pipeline.

- **Settings** are `renderer::PostProcess` (`<teserra/renderer/post_process.hpp>`): `bloom`, `colorGrade`, `vignette`, `aberration` and `distortion`, each with `enabled`, and `pixelStep` for the last two. They travel in `FramePacket::post`. Every `Scene` has the same type as a resource, `scene::PostProcess`, which extraction copies, so a game turns effects on and animates them there:

  ```cpp
  auto& post = level.world().resource<scene::PostProcess>();
  post.colorGrade = {.enabled = true, .saturation = 0.6F, .tint = {.r = 0.8F, .g = 0.9F, .b = 1.0F, .a = 1.0F}};
  ```

- **Color vision** (#744): `PostProcess::colorVision` puts the final picture through a 3x3 matrix in linear light, as the last effect, after the vignette, so it shows what the player gets. With `correct` off it simulates a deficiency (`Protanopia`, `Deuteranopia` or `Tritanopia`, the matrices of Machado, Oliveira and Fernandes 2009 at full severity) so a developer can check that a game reads without red against green; with it on it shifts the colors that the type confuses (the simulation's error is added back into green and blue, or into red and green for tritanopia) so a player can tell them apart. `strength` (0 to 1) blends with the identity. `colorVisionMatrix()` is the matrix, from CPU code that tests read; the pass (`color_vision.frag`) only multiplies by it, and a frame without it records no pass. The player's own correction is `AccessibilitySettings::colorblind` ([ecs.md](ecs.md#accessibility)), and the debug UI's Renderer window can switch the effect on a running game.
- **Order** is fixed: bloom, color grade, lens, vignette, composite. Each effect records in its own debug group inside `Post process`.
- **Lens:** `aberration` (`ChromaticAberration`) parts red and blue by up to `offset` pixels at the corners, nothing in the middle. `distortion` bends the picture with up to 4 `Shockwave`s (a ring around `center`, in the target's UVs, with a `radius` as a share of the picture's height and a `strength` in pixels) and up to 3 `HeatHaze`s (round patches whose rows shimmer; the game advances `Distortion::time`). Both run in one pass that reads the picture and writes a copy, with every shift a whole multiple of `pixelStep` target pixels and the sampling nearest: with `pixelStep` the size of an art pixel on screen, pixel art moves without blurring. The pass is recorded only while something would move a pixel (`active()`).
- **Bloom** keeps what is brighter than `threshold` (the largest channel, with a soft `knee`), halves it down a chain of up to `levels` (5, at most 8) `Rgba16Float` textures, blurs back up with a 3x3 tent and adds the result to the scene target, times `intensity / levels`.
- **Color grade** applies, in linear light, `tint` and `exposure` (stops), `contrast` around middle gray (0.18) and `saturation`. It writes one copy of the scene target's size and format, which the following effects and the composite use.
- **Vignette** blends `color` over the picture: nothing within `radius` of the way from the center to a corner, rising over `softness` to `intensity`.
- **HDR:** `SceneTargetConfig::hdr` (`AppConfig::sceneTarget`, or `Renderer::setSceneTarget()` at runtime) makes the scene target `Rgba16Float`, so light above 1 survives to bloom. The composite then brings it into the screen's range with `toneMapping`: `AcesFitted` (default) or `Clamp`, which shows colors in range as drawn. ACES (Narkowicz's fit) was chosen over AgX for being a few instructions and widely known; note that it also shifts colors below 1. Without HDR nothing exceeds 1, so bloom needs a `threshold` below 1.
- **What is processed:** the main scene target, at its resolution (a pixel-art game's effects are computed at its low resolution), including debug lines. Not camera render targets, the letterbox, the game UI or the debug UI.
- **Resources** are created when an effect first needs them, follow the scene target's size and are kept until the renderer is destroyed. A steady-state frame creates and allocates nothing. If one cannot be created, the error is logged and the effect is left out.
- **Debugging:** the debug UI's Renderer window turns the effects on and off; the Profiler shows the GPU time of `Post process` and of `Bloom`, `Color grade` and `Vignette` inside it.
- **Cost** at 1080p on the reference machine: bloom about 0.33 ms of GPU time, color grade 0.05 ms, vignette 0.03 ms ([benchmarks](../../benchmarks/README.md#post-processing-rendererpost_benchcpp)).
- **Not yet:** color lookup tables, a game's own effects (the render graph, #140).

## 3D readiness checklist

Apply this checklist to **every** 2D renderer or scene feature. Issues that touch rendering quote the relevant rows in their acceptance criteria.

| # | Rule | How v1 satisfies it | Review question |
|---|---|---|---|
| 1 | Transforms are 3D | `Transform` = `Vec3` position, `Quat` rotation, `Vec3` scale; `Mat4` world matrices | Does the feature store or accept only 2D transforms? |
| 2 | Vertex formats are data | Every vertex format is an RHI `VertexLayout`; positions are `Float3` | Is a 2D vertex struct assumed by the RHI or a shared shader? |
| 3 | Depth exists | Scene targets have depth attachments; pipeline depth state is explicit | Would adding depth testing require API changes? |
| 4 | Culling is bounds-based | Visibility uses `Aabb` (3D) against view bounds; 2D boxes have zero thickness | Is culling hard-coded to screen rectangles? |
| 5 | Cameras are general | Projection is a variant (ortho/perspective); view from transform | Does code assume an orthographic camera? |
| 6 | Sorting is key-based | 64-bit sort keys; layers are a key field, not a separate code path | Could opaque front-to-back / transparent back-to-front fit the same mechanism? |
| 7 | Materials are generic | Parameters come from reflection; no sprite-specific fields in `Material` | Does the material type know what a sprite is? |
| 8 | Assets are generic | Loaders are registered per type; textures/shaders are not special-cased | Could a mesh loader be added without touching the registry? |
| 9 | Conventions hold | Right-handed Y-up, depth `[0, 1]`, top-left UVs ([ADR-0024](../adr/0024-coordinate-conventions.md)) | Does the feature flip Y or remap depth itself? |
| 10 | No backend leaks | Only RHI types used ([rhi.md](rhi.md#what-must-not-leak-out-of-the-rhi)) | Does the feature need to know which backend runs? |

## Performance targets (v1)

- 10 000 moving sprites with 16 textures at 60 FPS on an integrated GPU (reference machine documented in [memory and performance](memory-and-performance.md#v1-performance-budget)).
- Zero heap allocations in `Renderer::render()` in steady state (verified by an allocation-counting test).
- Draw calls: one per batch; a scene with a single texture atlas renders in a handful of draws.
