#include <teserra/scene/render_extraction.hpp>

#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/light_shadows.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_contrast.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "markup_layout.hpp"
#include "text_effects.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

namespace teserra::scene {

namespace {

// A box that the first point it grows by replaces: min at +max, max at -max.
Aabb emptyBox() noexcept {
    constexpr f32 kMax = std::numeric_limits<f32>::max();
    return {.min = Vec3{kMax}, .max = Vec3{-kMax}};
}

void grow(Aabb& box, const Vec3& point) noexcept {
    box = math::merge(box, Aabb{.min = point, .max = point});
}

bool seenByAnyView(const Aabb& bounds, const std::vector<Aabb>& views) noexcept {
    return std::ranges::any_of(views, [&](const Aabb& view) { return math::intersects(bounds, view); });
}

renderer::ScreenFadeShape screenFadeShape(FadeShape shape) noexcept {
    switch (shape) {
        case FadeShape::Wipe:
            return renderer::ScreenFadeShape::Wipe;
        case FadeShape::Iris:
            return renderer::ScreenFadeShape::Iris;
        case FadeShape::Dissolve:
            return renderer::ScreenFadeShape::Dissolve;
        case FadeShape::Picture:
            return renderer::ScreenFadeShape::Picture;
        case FadeShape::Fade:
            break;
    }
    return renderer::ScreenFadeShape::Fade;
}

u8 unorm8(f32 value) noexcept {
    return static_cast<u8>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

u64 hashCombine(u64 seed, u64 value) noexcept {
    return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
}

// What a tilemap's chunk meshes are made from besides their tiles and placement: a change rebuilds them.
u64 meshTag(const TilemapRenderer& tilemap, rhi::TextureHandle texture, const Tilemap& map) noexcept {
    u64 tag = std::hash<const void*>{}(&tilemap.tileset.get());
    tag = hashCombine(tag, std::hash<rhi::TextureHandle>{}(texture));
    for (const f32 value :
         {tilemap.tint.r, tilemap.tint.g, tilemap.tint.b, tilemap.tint.a, map.tileSize.x, map.tileSize.y,
          map.grid.hexSideLength, map.artSize.x, map.artSize.y, map.artOffset.x, map.artOffset.y}) {
        tag = hashCombine(tag, std::bit_cast<u32>(value));
    }
    for (const u8 value : {static_cast<u8>(map.grid.orientation), static_cast<u8>(map.grid.staggerAxis),
                           static_cast<u8>(map.grid.staggerIndex)}) {
        tag = hashCombine(tag, value);
    }
    return tag;
}

constexpr usize kChunkTiles = static_cast<usize>(kTilemapChunkSize) * kTilemapChunkSize;

// The tile of a chunk at `index` of TilemapChunk::tiles, relative to the chunk's first tile.
IVec2 chunkTileAt(usize index) noexcept {
    return {static_cast<i32>(index % kTilemapChunkSize), static_cast<i32>(index / kTilemapChunkSize)};
}

// The order in which the tiles of a chunk draw, as indices of TilemapChunk::tiles: back to front, so art
// taller than its cell covers the cells behind it (Tiled's order, ADR-0041). The box highest up draws first,
// then from left to right. The order is the same in every chunk: chunks start on even coordinates, which
// keeps the stagger, and every box moves with its chunk.
std::array<u16, kChunkTiles> tileDrawOrder(const Tilemap& map) {
    static_assert(kTilemapChunkSize % 2 == 0 && kChunkTiles <= std::numeric_limits<u16>::max());
    std::array<Vec2, kChunkTiles> corners{};
    for (usize index = 0; index < kChunkTiles; ++index) {
        corners[index] = map.tileBox(chunkTileAt(index)).min;
    }
    std::array<u16, kChunkTiles> order{};
    std::iota(order.begin(), order.end(), u16{0});
    std::ranges::sort(order, [&](u16 a, u16 b) {
        return corners[a].y != corners[b].y ? corners[a].y > corners[b].y : corners[a].x < corners[b].x;
    });
    return order;
}

// Whether the chunk at `a` draws before the one at `b`, back to front like the tiles of a chunk
// (tileDrawOrder()): the chunk further up first, then from left to right. Up runs along y, and in an
// isometric grid along y - x. Art reaches up and not sideways, so in an orthogonal or isometric grid no tile
// of a chunk drawn later is behind a tile of an earlier one that it overlaps. In a staggered or hexagonal
// grid, the moved tiles at a chunk's side reach into the chunk beside it, whose rows emitChunks() then
// interleaves with its own (ADR-0041).
bool chunkDrawsBefore(const TileGrid& grid, IVec2 a, IVec2 b) noexcept {
    const bool isometric = grid.orientation == TileOrientation::Isometric;
    const i64 upA = isometric ? i64{a.y} - a.x : a.y;
    const i64 upB = isometric ? i64{b.y} - b.x : b.y;
    return upA != upB ? upA > upB : a.x < b.x;
}

// Appends `part` of a chunk's mesh to `items`, or grows the last item when it is the part of the same mesh
// just before it, at the same depth.
void pushChunkPart(std::vector<renderer::TilemapChunkDrawItem>& items,
                   const renderer::TilemapChunkDrawItem& part) {
    if (part.quadCount == 0) {
        return;
    }
    if (!items.empty()) {
        renderer::TilemapChunkDrawItem& last = items.back();
        if (last.vertexBuffer == part.vertexBuffer && last.firstQuad + last.quadCount == part.firstQuad &&
            last.sortDepth == part.sortDepth) {
            last.quadCount += part.quadCount;
            return;
        }
    }
    items.push_back(part);
}

// The quads that row `row` of `chunk` adds to its mesh: its tiles of the tileset (writeChunkVertices()).
u32 quadsInRow(const TilemapChunk& chunk, i32 row, const Tileset& tileset) noexcept {
    const std::span<const TileId> tiles = std::span{chunk.tiles}.subspan(
        static_cast<usize>(row) * kTilemapChunkSize, static_cast<usize>(kTilemapChunkSize));
    return static_cast<u32>(
        std::ranges::count_if(tiles, [&](TileId tile) { return tileset.contains(tile); }));
}

// Puts the seen chunks of `chunks` (in chunkDrawsBefore() order) in the packet as draw items like `item`. In
// a staggered or hexagonal grid, the chunks of a chunk row draw a tile row at a time, top row first, each row
// from left to right: the order of the whole row's tiles, as Tiled draws them. A mesh's quads are in rows
// already (tileDrawOrder()), so each row is one part of it.
void emitChunks(std::vector<ExtractedChunk>& chunks, const TileGrid& grid, const Tileset& tileset,
                const renderer::TilemapChunkDrawItem& item,
                std::vector<renderer::TilemapChunkDrawItem>& items) {
    const auto part = [&](const ExtractedChunk& extracted, u32 firstQuad, u32 quadCount) {
        renderer::TilemapChunkDrawItem drawn = item;
        drawn.vertexBuffer = extracted.mesh->vertexBuffer;
        drawn.firstQuad = firstQuad;
        drawn.quadCount = quadCount;
        return drawn;
    };
    if (grid.orientation != TileOrientation::Staggered && grid.orientation != TileOrientation::Hexagonal) {
        for (const ExtractedChunk& extracted : chunks) {
            if (extracted.mesh != nullptr) {
                pushChunkPart(items, part(extracted, 0, extracted.mesh->quadCount));
            }
        }
        return;
    }
    for (usize begin = 0; begin < chunks.size();) {
        usize end = begin + 1;
        while (end < chunks.size() && chunks[end].coord.y == chunks[begin].coord.y) {
            ++end;
        }
        for (i32 row = kTilemapChunkSize - 1; row >= 0; --row) {
            for (usize index = begin; index < end; ++index) {
                ExtractedChunk& extracted = chunks[index];
                if (extracted.mesh == nullptr) {
                    continue;
                }
                const u32 quads = quadsInRow(*extracted.chunk, row, tileset);
                pushChunkPart(items, part(extracted, extracted.quadsInPacket, quads));
                extracted.quadsInPacket += quads;
            }
        }
        begin = end;
    }
}

// The rows of tiles of a chunk in draw order (tileDrawOrder()): runs of `order` whose boxes have the same
// bottom edge, the first one highest up. The same in every chunk of a map.
void tileRows(const Tilemap& map, std::span<const u16> order, std::vector<TileRun>& rows) {
    rows.clear();
    f32 bottom = 0.0F;
    for (usize index = 0; index < order.size(); ++index) {
        const f32 y = map.tileBox(chunkTileAt(order[index])).min.y;
        if (rows.empty() || y != bottom) {
            rows.push_back({.first = static_cast<u16>(index), .count = 0});
            bottom = y;
        }
        ++rows.back().count;
    }
}

// Puts the seen chunks of a y-sorted layer in the packet as draw items like `item`: one part per row of tiles
// (`rows` of `order`), at the depth of the row's bottom edge in the world (ySortDepth()). The sprite pass
// orders the parts of every chunk by depth, so the rows of neighboring chunks interleave by themselves.
void emitYSortedChunks(std::span<const ExtractedChunk> chunks, const Tilemap& map, const Mat4& world,
                       const Tileset& tileset, std::span<const u16> order, std::span<const TileRun> rows,
                       const renderer::TilemapChunkDrawItem& item,
                       std::vector<renderer::TilemapChunkDrawItem>& items) {
    for (const ExtractedChunk& extracted : chunks) {
        if (extracted.mesh == nullptr) {
            continue;
        }
        const IVec2 origin = extracted.coord * kTilemapChunkSize;
        u32 firstQuad = 0;
        for (const TileRun& row : rows) {
            const std::span<const u16> tiles = order.subspan(row.first, row.count);
            const auto quads = static_cast<u32>(std::ranges::count_if(
                tiles, [&](u16 index) { return tileset.contains(extracted.chunk->tiles[index]); }));
            if (quads == 0) {
                continue;
            }
            const Vec2 bottomLeft = map.tileBox(origin + chunkTileAt(tiles.front())).min;
            renderer::TilemapChunkDrawItem part = item;
            part.vertexBuffer = extracted.mesh->vertexBuffer;
            part.firstQuad = firstQuad;
            part.quadCount = quads;
            part.sortDepth = ySortDepth((world * Vec4{bottomLeft, 0.0F, 1.0F}).y);
            pushChunkPart(items, part);
            firstQuad += quads;
        }
    }
}

// Writes the quads of the tiles of `chunk` at `chunkCoord` of `map`, placed by `world`, back to front
// (tileDrawOrder()), in the corner order of SpriteBatcher::writeVertices(). UVs are pulled in by a fraction
// of a texel, so a sample at a tile's edge never reaches the neighboring tile of the sheet. Returns whether
// the chunk has an animated tile, which `seconds` (game time) picks the frame of.
bool writeChunkVertices(const TilemapChunk& chunk, IVec2 chunkCoord, const Tilemap& map, const Mat4& world,
                        const Tileset& tileset, f64 seconds, Vec2 uvInset, std::array<u8, 4> color,
                        std::vector<renderer::SpriteVertex>& vertices) {
    vertices.clear();
    bool animated = false;
    const IVec2 origin = chunkCoord * kTilemapChunkSize;
    for (const u16 index : tileDrawOrder(map)) {
        const TileId tile = chunk.tiles[index];
        if (!tileset.contains(tile)) {
            continue; // no tile, or an id the tileset does not have
        }
        const auto [min, max] = map.tileArtBox(origin + chunkTileAt(index));
        // An animated tile draws as the frame of the moment, with its own flip flags.
        const TileId drawn = tileset.shown(tile, seconds);
        animated = animated || tileset.isAnimated(tile);
        const renderer::UvRect uv = tileset.uv(drawn);
        const Vec2 uvMin = uv.min + uvInset;
        const Vec2 uvMax = uv.max - uvInset;
        // The corner of the screen quad at (cx, cy) in the unit square (origin top-left) shows that point
        // of the tile's art, turned by the tile's flip flags.
        const auto corner = [&](f32 px, f32 py, f32 cx, f32 cy) {
            const Vec2 art = tileArtCorner(tile, {cx, cy});
            vertices.push_back(
                {.position = Vec3{world * Vec4{px, py, 0.0F, 1.0F}},
                 .uv = {uvMin.x + (art.x * (uvMax.x - uvMin.x)), uvMin.y + (art.y * (uvMax.y - uvMin.y))},
                 .color = color});
        };
        // Top-left, bottom-left, bottom-right, top-right; UVs have their origin at the top-left.
        corner(min.x, max.y, 0.0F, 0.0F);
        corner(min.x, min.y, 0.0F, 1.0F);
        corner(max.x, min.y, 1.0F, 1.0F);
        corner(max.x, max.y, 1.0F, 0.0F);
    }
    return animated;
}

// Rounds `value` to the nearest whole multiple of 1 / pixelsPerUnit.
f32 roundToPixel(f32 value, f32 pixelsPerUnit) noexcept {
    return std::round(value * pixelsPerUnit) / pixelsPerUnit;
}

// The PixelSnap of the scene, or 0 without one (or with one that is not above 0).
f32 snapPixelsPerUnit(ecs::SystemContext& context) {
    const PixelSnap* const snap = context.tryResource<const PixelSnap>();
    return snap != nullptr && snap->pixelsPerUnit > 0.0F ? snap->pixelsPerUnit : 0.0F;
}

void extractTilemaps(ecs::SystemContext& context, RenderExtraction& extraction, f32 pixelsPerUnit) {
    TESERRA_PROFILE_SCOPE("Tilemaps");
    renderer::ChunkMeshCache& cache = *extraction.chunkMeshes;
    for (auto [entity, map, tilemap, globalTransform] :
         context.view<Tilemap, const TilemapRenderer, const GlobalTransform>()) {
        if (!tilemap.visible || !tilemap.tileset.isReady()) {
            continue;
        }
        const GlobalTransform global{.matrix = pixelsPerUnit > 0.0F
                                                   ? snapToPixels(globalTransform.matrix, pixelsPerUnit)
                                                   : globalTransform.matrix};
        const Tileset& tileset = tilemap.tileset.get();
        const u32 renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity));
        const assets::Asset<renderer::Texture>& texture = tileset.sheet().texture();
        if (!texture.isReady()) {
            continue;
        }
        const rhi::TextureHandle textureHandle = texture.get().handle();
        const Vec2 uvInset =
            texture.isFallback() || texture.get().size().x == 0 || texture.get().size().y == 0
                ? Vec2{0.0F}
                : Vec2{1.0F / 64.0F} / Vec2{texture.get().size()};
        const std::array<u8, 4> color{unorm8(tilemap.tint.r), unorm8(tilemap.tint.g), unorm8(tilemap.tint.b),
                                      unorm8(tilemap.tint.a)};
        const u64 tag = meshTag(tilemap, textureHandle, map);
        // Chunks with animated tiles are made from the frame each tile shows, so they rebuild when it
        // changes.
        const f64 seconds = context.resource<const Time>().elapsedSeconds();
        const u64 animatedTag = tag ^ tileset.animationPhase(seconds);
        const u64 owner = std::hash<ecs::Entity>{}(entity);
        // The rows of a chunk, for the layers drawn by height.
        std::array<u16, kChunkTiles> order{};
        if (tilemap.ySortLayers != 0) {
            order = tileDrawOrder(map);
            tileRows(map, order, extraction.tileRows);
        }

        for (u32 layerIndex = 0; layerIndex < map.layers.size(); ++layerIndex) {
            TilemapLayer& layer = map.layers[layerIndex];
            const auto drawLayer = static_cast<i16>(
                std::clamp<i32>(tilemap.layer + (static_cast<i32>(layerIndex) * tilemap.layerSpacing),
                                std::numeric_limits<i16>::min(), std::numeric_limits<i16>::max()));
            // Back to front (chunkDrawsBefore()): the sprite pass keeps the order of a layer's chunks.
            std::vector<ExtractedChunk>& chunks = extraction.chunkOrder;
            chunks.clear();
            layer.forEachChunk([&](IVec2 chunkCoord, const TilemapChunk& chunk) {
                chunks.push_back({.coord = chunkCoord, .chunk = &chunk});
            });
            std::ranges::sort(chunks, [&](const ExtractedChunk& a, const ExtractedChunk& b) {
                return chunkDrawsBefore(map.grid, a.coord, b.coord);
            });
            for (ExtractedChunk& extracted : chunks) {
                const IVec2 chunkCoord = extracted.coord;
                const TilemapChunk& chunk = *extracted.chunk;
                if (!seenByAnyView(chunkBounds(chunkCoord, map, global.matrix), extraction.viewBounds)) {
                    ++extraction.culledChunks;
                    continue; // built when it comes into view; a dirty chunk stays dirty until then
                }
                const renderer::ChunkMeshKey key{
                    .scope = &extraction, .owner = owner, .layer = layerIndex, .chunk = chunkCoord};
                const renderer::ChunkMesh* mesh = cache.find(key);
                if (mesh == nullptr || chunk.dirty || mesh->tag != (mesh->animated ? animatedTag : tag) ||
                    mesh->world != global.matrix) {
                    const bool animated =
                        writeChunkVertices(chunk, chunkCoord, map, global.matrix, tileset, seconds, uvInset,
                                           color, extraction.chunkVertices);
                    Result<const renderer::ChunkMesh*> built = cache.build(
                        key, extraction.chunkVertices, global.matrix, animated ? animatedTag : tag, animated);
                    if (!built) {
                        TESERRA_LOG_ERROR(LogCategory::Renderer, "Cannot build tilemap chunk ({}, {}): {}",
                                          chunkCoord.x, chunkCoord.y, built.error());
                        continue;
                    }
                    mesh = *built;
                    ++extraction.builtChunks;
                    layer.clearDirty(chunkCoord);
                }
                extracted.mesh = mesh;
            }
            const renderer::TilemapChunkDrawItem item{.texture = textureHandle,
                                                      .sampling = texture.get().sampling(),
                                                      .blend = tilemap.blend,
                                                      .layer = drawLayer,
                                                      .renderLayers = renderLayers};
            if (layerIndex < std::numeric_limits<u32>::digits &&
                (tilemap.ySortLayers & (1U << layerIndex)) != 0) {
                emitYSortedChunks(chunks, map, global.matrix, tileset, order, extraction.tileRows, item,
                                  extraction.packet.tilemapChunks);
            } else {
                emitChunks(chunks, map.grid, tileset, item, extraction.packet.tilemapChunks);
            }
        }
    }
}

} // namespace

Aabb viewBounds(const renderer::CameraData& camera) noexcept {
    Aabb box = emptyBox();
    // The corners of clip space: x and y in [-1, 1], depth in [0, 1] (ADR-0024).
    for (const f32 x : {-1.0F, 1.0F}) {
        for (const f32 y : {-1.0F, 1.0F}) {
            for (const f32 z : {0.0F, 1.0F}) {
                const Vec4 corner = camera.inverseViewProjection * Vec4{x, y, z, 1.0F};
                grow(box, Vec3{corner} / corner.w);
            }
        }
    }
    return box;
}

Aabb spriteBounds(const SpriteRenderer& sprite, const Mat4& world) noexcept {
    // The quad's corners as the sprite batcher places them: x grows right and y up from the pivot, which is
    // normalized from the image's top-left corner.
    const f32 left = -sprite.pivot.x * sprite.size.x;
    const f32 right = (1.0F - sprite.pivot.x) * sprite.size.x;
    const f32 top = sprite.pivot.y * sprite.size.y;
    const f32 bottom = (sprite.pivot.y - 1.0F) * sprite.size.y;
    Aabb box = emptyBox();
    for (const Vec2 corner :
         std::array{Vec2{left, top}, Vec2{left, bottom}, Vec2{right, bottom}, Vec2{right, top}}) {
        grow(box, Vec3{world * Vec4{corner, 0.0F, 1.0F}});
    }
    return box;
}

namespace {

// Adds `sprite` bent by `deform` to the packet as a mesh of its grid (docs/architecture/renderer.md#deformed-
// sprites), each corner at its UV and moved by its offset. False, adding nothing, when it is outside every
// view.
bool addDeformedSprite(RenderExtraction& extraction, const SpriteRenderer& sprite, const SpriteDeform& deform,
                       const Mat4& world, rhi::TextureHandle texture, const assets::TextureSampling& sampling,
                       f32 sortDepth, u32 renderLayers, const Color& flash) {
    renderer::FramePacket& packet = extraction.packet;
    const u32 columns = std::max(deform.columns, 1U);
    const u32 rows = std::max(deform.rows, 1U);
    const usize firstVertex = packet.meshVertices.size();
    const usize firstIndex = packet.meshIndices.size();
    const std::array<u8, 4> color = renderer::unorm8(sprite.tint);
    const std::array<u8, 4> flashColor = renderer::unorm8(flash);
    const Vec2 uvSize = sprite.uv.max - sprite.uv.min;
    Aabb box = emptyBox();
    for (u32 row = 0; row <= rows; ++row) {
        for (u32 column = 0; column <= columns; ++column) {
            // From the image's top-left corner, as the quad of an unbent sprite is placed: x right, y up.
            const Vec2 along{static_cast<f32>(column) / static_cast<f32>(columns),
                             static_cast<f32>(row) / static_cast<f32>(rows)};
            Vec2 local{(along.x - sprite.pivot.x) * sprite.size.x,
                       (sprite.pivot.y - along.y) * sprite.size.y};
            const usize corner = (usize{row} * (usize{columns} + 1)) + column;
            if (corner < deform.offsets.size()) {
                local += deform.offsets[corner];
            }
            const Vec3 position{world * Vec4{local, 0.0F, 1.0F}};
            grow(box, position);
            packet.meshVertices.push_back({.position = position,
                                           .uv = sprite.uv.min + (along * uvSize),
                                           .color = color,
                                           .flash = flashColor});
        }
    }
    if (!seenByAnyView(box, extraction.viewBounds)) {
        packet.meshVertices.resize(firstVertex);
        return false;
    }
    // Each cell as a sprite's quad: top left, bottom left, bottom right, then top left, bottom right, top
    // right.
    const u32 stride = columns + 1;
    for (u32 row = 0; row < rows; ++row) {
        for (u32 column = 0; column < columns; ++column) {
            const u32 topLeft = (row * stride) + column;
            const u32 bottomLeft = topLeft + stride;
            for (const u32 index :
                 {topLeft, bottomLeft, bottomLeft + 1, topLeft, bottomLeft + 1, topLeft + 1}) {
                packet.meshIndices.push_back(index);
            }
        }
    }
    packet.meshes.push_back({.firstVertex = static_cast<u32>(firstVertex),
                             .vertexCount = static_cast<u32>(packet.meshVertices.size() - firstVertex),
                             .firstIndex = static_cast<u32>(firstIndex),
                             .indexCount = static_cast<u32>(packet.meshIndices.size() - firstIndex),
                             .texture = texture,
                             .sampling = sampling,
                             .blend = sprite.blend,
                             .layer = sprite.layer,
                             .renderLayers = renderLayers,
                             .sortDepth = sortDepth});
    return true;
}

} // namespace

Mat4 snapToPixels(Mat4 world, f32 pixelsPerUnit) noexcept {
    world[3].x = roundToPixel(world[3].x, pixelsPerUnit);
    world[3].y = roundToPixel(world[3].y, pixelsPerUnit);
    return world;
}

Mat4 snapSpriteToPixels(const SpriteRenderer& sprite, Mat4 world, f32 pixelsPerUnit) noexcept {
    // The bottom-left corner of the quad, as spriteBounds() places it.
    const Vec2 corner{-sprite.pivot.x * sprite.size.x, (sprite.pivot.y - 1.0F) * sprite.size.y};
    const Vec4 placed = world * Vec4{corner, 0.0F, 1.0F};
    world[3].x += roundToPixel(placed.x, pixelsPerUnit) - placed.x;
    world[3].y += roundToPixel(placed.y, pixelsPerUnit) - placed.y;
    return world;
}

Aabb chunkBounds(IVec2 chunkCoord, const Tilemap& map, const Mat4& world) noexcept {
    // Every box and art box moves with its tile's coordinates, but for the stagger of every other row or
    // column: the outermost boxes are among the two first and two last rows and columns.
    const IVec2 first = chunkCoord * kTilemapChunkSize;
    const IVec2 last = first + IVec2{kTilemapChunkSize - 1};
    const std::array<i32, 4> columns{first.x, first.x + 1, last.x - 1, last.x};
    const std::array<i32, 4> rows{first.y, first.y + 1, last.y - 1, last.y};
    Vec2 min{std::numeric_limits<f32>::max()};
    Vec2 max{std::numeric_limits<f32>::lowest()};
    for (const i32 y : rows) {
        for (const i32 x : columns) {
            for (const TileBox box : {map.tileBox({x, y}), map.tileArtBox({x, y})}) {
                min = {std::min(min.x, box.min.x), std::min(min.y, box.min.y)};
                max = {std::max(max.x, box.max.x), std::max(max.y, box.max.y)};
            }
        }
    }
    Aabb bounds = emptyBox();
    for (const Vec2 corner : std::array{min, Vec2{min.x, max.y}, max, Vec2{max.x, min.y}}) {
        grow(bounds, Vec3{world * Vec4{corner, 0.0F, 1.0F}});
    }
    return bounds;
}

namespace {

// Whether `tag` is reported for the first time. A game that makes such text every frame must not fill the log
// or the memory, so it ends after a number of different ones.
bool isFirstReport(RenderExtraction& extraction, std::string_view tag) {
    constexpr usize kMaxReported = 64;
    if (extraction.reportedMarkup.size() >= kMaxReported ||
        std::ranges::find(extraction.reportedMarkup, tag) != extraction.reportedMarkup.end()) {
        return false;
    }
    extraction.reportedMarkup.emplace_back(tag);
    return true;
}

// Logs the tags of `source` that are not valid and the images that `images` does not have, each once
// (ADR-0045).
void reportMarkupErrors(RenderExtraction& extraction, std::string_view source, const TextImages* images) {
    const MarkupResult& markup = extraction.textMarkup;
    for (const MarkupError& error : markup.errors) {
        const std::string_view tag = source.substr(error.begin, error.end - error.begin);
        if (isFirstReport(extraction, tag)) {
            TESERRA_LOG_WARN(LogCategory::Scene, "Text markup: '{}' is not a tag, so it shows as written",
                             tag);
        }
    }
    if (markup.images.empty()) {
        return;
    }
    for (const MarkupRun& run : markup.runs) {
        if (run.image == 0 || textImageOf(run, markup, source, images) != nullptr) {
            continue;
        }
        const MarkupImage& named = markup.images[run.image - 1];
        const std::string_view name = source.substr(named.begin, named.end - named.begin);
        if (isFirstReport(extraction, name)) {
            TESERRA_LOG_WARN(LogCategory::Scene, "Text markup: TextImages has no image named '{}'", name);
        }
    }
}

// Lays `text` out in `font` and its fallbacks into extraction.textLayout (#690); extraction.fontChain says
// which font drew each glyph. The characters no font has are reported once. A text with markup is laid out
// without its tags, and extraction.textMarkup has its runs.
void layoutTextInChain(RenderExtraction& extraction, const renderer::Font& font, const Text& text,
                       const TextImages* images) {
    if (text.markup) {
        parseMarkup(text.text, extraction.textMarkup);
        reportMarkupErrors(extraction, text.text, images);
    }
    prepareTextLayout(font, text.markup ? &extraction.textMarkup : nullptr, text.text, images,
                      extraction.fontChain, extraction.fontDataChain, extraction.textRuns);
    renderer::layoutText(extraction.fontDataChain, text.markup ? extraction.textMarkup.plain : text.text,
                         {.size = text.size,
                          .align = text.align,
                          .wrapWidth = text.wrapWidth,
                          .lineSpacing = text.lineSpacing},
                         extraction.textRuns, extraction.textLayout);
    for (const u32 codepoint : extraction.textLayout.missing) {
        font.reportMissingGlyph(codepoint);
    }
}

// How far the effects of a text's markup can move a glyph, in the units of its size.
f32 effectReach(const RenderExtraction& extraction, const Text& text) noexcept {
    f32 largest = 0.0F;
    if (text.markup) {
        for (const MarkupRun& run : extraction.textMarkup.runs) {
            if (run.effects.wave || run.effects.shake) {
                largest = std::max(largest, run.size);
            }
        }
    }
    return largest * text.size * kTextEffectReach;
}

// What a glyph looks like beside its shape.
struct GlyphLook {
    Color tint{};
    // From its place in the layout, by the effects of its run.
    Vec2 offset{0.0F};
    // The image to draw instead of a letter, or null.
    const TextImage* image = nullptr;
};

// The looks of a text's glyphs: the text's own color, times the color of the markup run a glyph is in, and
// the run's effects.
class GlyphLooks {
public:
    // `seconds`: the scene's time. `motion`: how much of the effects the player wants, 0 to 1.
    // `background`: what is behind the text when the player asked for high contrast, against which each color
    // is made readable (#829).
    GlyphLooks(const RenderExtraction& extraction, const Text& text, const TextImages* images, f64 seconds,
               f32 motion, const std::optional<Color>& background = {}) noexcept
        : m_text(text.color),
          m_markup(&extraction.textMarkup),
          m_source(text.text),
          m_images(images),
          m_size(text.size),
          m_seconds(motion > 0.0F ? seconds : 0.0),
          m_motion(std::clamp(motion, 0.0F, 1.0F)),
          m_background(background) {
        if (text.markup) {
            m_runs = extraction.textMarkup.runs;
        }
    }

    // Draws link `link` (MarkupRun::link, 0 for none) in `color` instead of its own.
    void hoverLink(u32 link, const Color& color) noexcept {
        m_hovered = link;
        m_hoverColor = color;
    }

    // The look of the text's next glyph, which is of its byte `source`. Ask once for each, in their order.
    [[nodiscard]] GlyphLook next(u32 source) noexcept {
        const u32 index = m_index++;
        while (!m_runs.empty() && source >= m_runs.front().end) {
            m_runs = m_runs.subspan(1);
        }
        GlyphLook look{.tint = m_text};
        if (!m_runs.empty() && source >= m_runs.front().begin) {
            const MarkupRun& run = m_runs.front();
            // Under high contrast a rainbow would jump between black and white.
            Color tint = run.color;
            if (run.link != 0 && run.link == m_hovered) {
                tint = m_hoverColor;
            } else if (run.effects.rainbow && !m_background) {
                tint = rainbowColor(rainbowHue(index, m_seconds));
            }
            look.tint = {.r = m_text.r * tint.r,
                         .g = m_text.g * tint.g,
                         .b = m_text.b * tint.b,
                         .a = m_text.a * tint.a};
            if (run.effects.any() && m_motion > 0.0F) {
                look.offset =
                    textEffectOffset(run.effects, index, m_seconds) * (m_size * run.size * m_motion);
            }
            look.image = textImageOf(run, *m_markup, m_source, m_images);
            if (look.image != nullptr) {
                // Its own colors, and the alpha of the text.
                look.tint = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = m_text.a * run.color.a};
                return look;
            }
        }
        if (m_background) {
            look.tint = highContrastTextColor(look.tint, *m_background);
        }
        return look;
    }

private:
    Color m_text;
    const MarkupResult* m_markup;
    std::string_view m_source;
    const TextImages* m_images;
    f32 m_size;
    f64 m_seconds;
    f32 m_motion;
    u32 m_index = 0;
    u32 m_hovered = 0;
    Color m_hoverColor{};
    std::optional<Color> m_background;
    std::span<const MarkupRun> m_runs;
};

// The sprite of a glyph without its place: a part of its font's atlas, or an image. Without a texture there
// is nothing to draw yet.
renderer::SpriteDrawItem glyphSprite(const RenderExtraction& extraction,
                                     const renderer::PositionedGlyph& glyph, const GlyphLook& look) {
    renderer::SpriteDrawItem item{.uv = glyph.uv,
                                  .size = glyph.max - glyph.min,
                                  .tint = look.tint,
                                  .blend = renderer::SpriteBlend::Alpha};
    if (look.image != nullptr) {
        item.uv = look.image->uv;
        if (look.image->texture.isReady()) {
            item.texture = look.image->texture.get().handle();
        }
        return item;
    }
    const renderer::Font& font = *extraction.fontChain[glyph.font];
    item.texture = font.atlas().get().handle();
    item.material = &font.material();
    return item;
}

// The player's settings for the engine's effects (#637); the defaults when the scene has none.
AccessibilitySettings accessibilityOf(ecs::SystemContext& context) {
    const AccessibilitySettings* const settings = context.tryResource<const AccessibilitySettings>();
    return settings != nullptr ? *settings : AccessibilitySettings{};
}

// Every visible Text becomes one sprite per glyph, drawn with its font's material (#381).
void extractTexts(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_SCOPE("Texts");
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    const f64 seconds = context.resource<const Time>().elapsedSeconds();
    const f32 motion = accessibilityOf(context).shake;
    for (const auto& [entity, text, global] : context.view<const Text, const GlobalTransform>()) {
        if (!text.visible || text.text.empty() || context.has<UiRect>(entity)) {
            continue;
        }
        const u32 renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity));
        const assets::Asset<renderer::Font>& asset =
            !text.font.isNull() ? text.font : (fallback != nullptr ? fallback->font : text.font);
        if (!asset.isReady()) {
            continue;
        }
        const renderer::Font& font = asset.get();
        if (!font.atlas().isReady()) {
            continue;
        }
        const TextImages* const images = context.tryGet<const TextImages>(entity);
        layoutTextInChain(extraction, font, text, images);
        const renderer::TextLayout& layout = extraction.textLayout;
        // The block's top-left corner is at -pivot * size from the origin (y up, so the block goes down).
        const Vec2 offset{-text.pivot.x * layout.size.x, text.pivot.y * layout.size.y};
        Aabb block = emptyBox();
        const f32 reach = effectReach(extraction, text);
        const Vec2 low = offset - Vec2{reach, layout.size.y + reach};
        const Vec2 high = offset + Vec2{layout.size.x + reach, reach};
        for (const Vec2 corner : std::array{low, Vec2{low.x, high.y}, high, Vec2{high.x, low.y}}) {
            grow(block, Vec3{global.matrix * Vec4{corner, 0.0F, 1.0F}});
        }
        if (!seenByAnyView(block, extraction.viewBounds)) {
            continue;
        }
        GlyphLooks looks(extraction, text, images, seconds, motion);
        for (const renderer::PositionedGlyph& glyph : layout.glyphs) {
            const GlyphLook look = looks.next(glyph.source);
            renderer::SpriteDrawItem item = glyphSprite(extraction, glyph, look);
            if (item.texture == rhi::TextureHandle{}) {
                continue;
            }
            Mat4 place{1.0F};
            place[3] = Vec4{glyph.min + offset + look.offset, 0.0F, 1.0F};
            item.world = global.matrix * place;
            item.pivot = {0.0F, 1.0F}; // the quad's bottom-left corner at the glyph's position
            item.layer = text.layer;
            item.renderLayers = renderLayers;
            item.sortDepth = text.sortDepth;
            item.emissive = text.emissive;
            extraction.packet.sprites.push_back(item);
        }
    }
}

// An axis-aligned UI quad from `min` to `max` showing `uv`, cut to `clip`: false when nothing is left.
bool clipQuad(const Rect& clip, Vec2& min, Vec2& max, renderer::UvRect& uv) noexcept {
    const Vec2 cutMin{std::max(min.x, clip.position.x), std::max(min.y, clip.position.y)};
    const Vec2 cutMax{std::min(max.x, clip.position.x + clip.size.x),
                      std::min(max.y, clip.position.y + clip.size.y)};
    if (cutMin.x >= cutMax.x || cutMin.y >= cutMax.y) {
        return false;
    }
    const Vec2 size = max - min;
    const Vec2 uvSize = uv.max - uv.min;
    // The image's rows go down from the top of the quad.
    uv = {.min = {uv.min.x + (((cutMin.x - min.x) / size.x) * uvSize.x),
                  uv.min.y + (((max.y - cutMax.y) / size.y) * uvSize.y)},
          .max = {uv.min.x + (((cutMax.x - min.x) / size.x) * uvSize.x),
                  uv.min.y + (((max.y - cutMin.y) / size.y) * uvSize.y)}};
    min = cutMin;
    max = cutMax;
    return true;
}

// Adds the UI quad at `corner` (bottom-left, before the visual transform) of `size` to the UI sprites, cut to
// the clip of `resolved` when its visual transform keeps it axis-aligned.
void pushUiQuad(std::vector<renderer::SpriteDrawItem>& sprites, const UiResolved& resolved, Vec2 corner,
                Vec2 size, renderer::SpriteDrawItem item) {
    item.pivot = {0.0F, 1.0F}; // the quad's bottom-left corner at its origin
    item.layer = resolved.layer;
    const Mat4& visual = resolved.visual;
    const bool axisAligned =
        visual[0][1] == 0.0F && visual[1][0] == 0.0F && visual[0][0] > 0.0F && visual[1][1] > 0.0F;
    if (resolved.clipped && axisAligned) {
        Vec2 min = Vec2{visual * Vec4{corner, 0.0F, 1.0F}};
        Vec2 max = Vec2{visual * Vec4{corner + size, 0.0F, 1.0F}};
        if (!clipQuad(resolved.clip, min, max, item.uv)) {
            return;
        }
        item.world = Mat4{1.0F};
        item.world[3] = Vec4{min, 0.0F, 1.0F};
        item.size = max - min;
    } else {
        Mat4 place{1.0F};
        place[3] = Vec4{corner, 0.0F, 1.0F};
        item.world = visual * place;
        item.size = size;
    }
    sprites.push_back(item);
}

// The nine pieces of `item` over the rect at `corner` of `size` (UI units), from borders in texels of a
// texture `texture` texels large: corners keep their size, edges and the middle stretch.
void pushNineSlice(std::vector<renderer::SpriteDrawItem>& sprites, const UiResolved& resolved, Vec2 corner,
                   Vec2 size, const UiNineSlice& slice, Vec2 texture, const renderer::SpriteDrawItem& item) {
    const f32 unit = slice.unitsPerTexel;
    Vec4 units = slice.border * unit; // left, top, right, bottom
    // A rect smaller than its borders shrinks them in proportion.
    const f32 across = units.x + units.z;
    const f32 down = units.y + units.w;
    if (across > size.x && across > 0.0F) {
        units.x *= size.x / across;
        units.z *= size.x / across;
    }
    if (down > size.y && down > 0.0F) {
        units.y *= size.y / down;
        units.w *= size.y / down;
    }
    const std::array<f32, 4> xs{0.0F, units.x, size.x - units.z, size.x};
    const std::array<f32, 4> ys{0.0F, units.w, size.y - units.y, size.y}; // bottom to top
    const renderer::UvRect uv = item.uv;
    const std::array<f32, 4> us{uv.min.x, uv.min.x + (slice.border.x / texture.x),
                                uv.max.x - (slice.border.z / texture.x), uv.max.x};
    // The image's rows go down from the top: the bottom of the rect shows the bottom of the region.
    const std::array<f32, 4> vs{uv.max.y, uv.max.y - (slice.border.w / texture.y),
                                uv.min.y + (slice.border.y / texture.y), uv.min.y};
    for (usize row = 0; row < 3; ++row) {
        for (usize column = 0; column < 3; ++column) {
            const Vec2 piece{xs[column + 1] - xs[column], ys[row + 1] - ys[row]};
            if (piece.x <= 0.0F || piece.y <= 0.0F) {
                continue;
            }
            renderer::SpriteDrawItem part = item;
            part.uv = {.min = {us[column], vs[row + 1]}, .max = {us[column + 1], vs[row]}};
            pushUiQuad(sprites, resolved, corner + Vec2{xs[column], ys[row]}, piece, part);
        }
    }
}

// The part of the rect a bar filled to `value` covers.
std::pair<Vec2, Vec2> filledPart(const Rect& rect, f32 value, UiFillDirection direction) noexcept {
    const f32 amount = std::clamp(value, 0.0F, 1.0F);
    switch (direction) {
        case UiFillDirection::LeftToRight:
            break;
        case UiFillDirection::RightToLeft:
            return {{rect.position.x + (rect.size.x * (1.0F - amount)), rect.position.y},
                    {rect.size.x * amount, rect.size.y}};
        case UiFillDirection::BottomToTop:
            return {rect.position, {rect.size.x, rect.size.y * amount}};
    }
    return {rect.position, {rect.size.x * amount, rect.size.y}};
}

// A sprite's flash at the share the player allows.
Color flashAt(Color flash, f32 share) noexcept {
    flash.a *= share;
    return flash;
}

// Deeper than any hierarchy the transform system accepts, so a cycle that was not asserted away ends.
constexpr int kMaxUiAncestors = 64;

// What is behind a text of the UI: the sprites on its entity and above it, over the clear color (#829).
Color uiTextBackground(ecs::SystemContext& context, ecs::Entity entity, Color clear) {
    Backdrop backdrop(ContrastOptions{}.minBackgroundAlpha);
    for (int step = 0; step < kMaxUiAncestors && !entity.isNull(); ++step) {
        const SpriteRenderer* const sprite = context.tryGet<const SpriteRenderer>(entity);
        if (sprite != nullptr && !backdrop.add(sprite->visible, sprite->tint)) {
            break;
        }
        const Parent* const parent = context.tryGet<const Parent>(entity);
        entity = parent != nullptr ? parent->entity : ecs::Entity{};
    }
    return backdrop.over(compositeOver(clear, Color{}));
}

// The game UI (docs/adr/0032-game-ui.md): every visible UiRect's SpriteRenderer fills it, and its Text is
// laid out inside it, in a list of their own drawn through the UI view.
void extractUi(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    const Vec2 size = uiScreenSize(context.resource<const UiSettings>(), screen.outputSize);
    if (size.x <= 0.0F || size.y <= 0.0F) {
        return;
    }
    std::vector<renderer::SpriteDrawItem>& sprites = extraction.packet.uiSprites;
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    const bool highContrast = accessibilityOf(context).highContrast;
    Color clear{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    if (highContrast) {
        bool first = true;
        for (const auto& [cameraEntity, camera] : context.view<const Camera>()) {
            if (first) {
                clear = camera.clearColor; // the first camera's, as the contrast check takes it
                first = false;
            }
        }
    }
    for (const auto& [entity, resolved, rect] : context.view<const UiResolved, const UiRect>()) {
        if (!resolved.visible ||
            (resolved.clipped && (resolved.clip.size.x <= 0.0F || resolved.clip.size.y <= 0.0F))) {
            continue;
        }
        const f32 depth = static_cast<f32>(resolved.depth) * 4.0F;
        if (const SpriteRenderer* sprite = context.tryGet<const SpriteRenderer>(entity);
            sprite != nullptr && sprite->visible) {
            rhi::TextureHandle texture{};
            assets::TextureSampling sampling{};
            if (!sprite->renderTarget.isNull()) {
                const renderer::FrameTarget* const target =
                    extraction.renderer != nullptr ? extraction.renderer->renderTarget(sprite->renderTarget)
                                                   : nullptr;
                texture = target != nullptr ? target->texture : rhi::TextureHandle{};
            } else if (sprite->texture.isReady()) {
                texture = sprite->texture.get().handle();
                sampling = sprite->texture.get().sampling();
            }
            if (!texture.isNull()) {
                const renderer::SpriteDrawItem item{
                    .uv = sprite->uv,
                    .tint = sprite->tint,
                    .flash = flashAt(sprite->flash, accessibilityOf(context).flash),
                    .texture = texture,
                    .sampling = sampling,
                    .blend = sprite->blend,
                    .material = sprite->material.isReady() ? &sprite->material.get() : nullptr,
                    .sortDepth = depth};
                const UiNineSlice* slice = context.tryGet<const UiNineSlice>(entity);
                if (slice != nullptr && sprite->texture.isLoaded()) {
                    pushNineSlice(sprites, resolved, resolved.rect.position, resolved.rect.size, *slice,
                                  Vec2{sprite->texture.get().size()}, item);
                } else if (item.tint.a > 0.0F) {
                    pushUiQuad(sprites, resolved, resolved.rect.position, resolved.rect.size, item);
                }
                // Bars and sliders fill part of the rect over the sprite, with its texture.
                const auto fill = [&](f32 value, UiFillDirection direction, Color color, f32 above) {
                    const auto [corner, part] = filledPart(resolved.rect, value, direction);
                    if (part.x > 0.0F && part.y > 0.0F) {
                        renderer::SpriteDrawItem filled = item;
                        filled.tint = color;
                        filled.sortDepth = depth + above;
                        pushUiQuad(sprites, resolved, corner, part, filled);
                    }
                };
                if (const UiProgressBar* bar = context.tryGet<const UiProgressBar>(entity)) {
                    if (bar->trail > bar->value) {
                        fill(bar->trail, bar->direction, bar->trailColor, 0.25F);
                    }
                    fill(bar->value, bar->direction, bar->fill, 0.5F);
                }
                if (const UiSlider* slider = context.tryGet<const UiSlider>(entity)) {
                    fill(slider->value, UiFillDirection::LeftToRight, slider->fill, 0.5F);
                }
            }
        }
        const Text* text = context.tryGet<const Text>(entity);
        if (text == nullptr || !text->visible || text->text.empty()) {
            continue;
        }
        const assets::Asset<renderer::Font>& asset =
            !text->font.isNull() ? text->font : (fallback != nullptr ? fallback->font : text->font);
        if (!asset.isReady() || !asset.get().atlas().isReady()) {
            continue;
        }
        const renderer::Font& font = asset.get();
        const TextImages* const images = context.tryGet<const TextImages>(entity);
        layoutTextInChain(extraction, font, *text, images);
        const renderer::TextLayout& layout = extraction.textLayout;
        const UiTextPadding* const padding = context.tryGet<const UiTextPadding>(entity);
        const Vec2 origin = uiTextOrigin(resolved.rect, *text, layout.size,
                                         padding != nullptr ? padding->padding : Vec4{0.0F});
        const f64 seconds = context.resource<const Time>().elapsedSeconds();
        // High contrast draws a color with under 7 : 1 against what is behind the text black or white.
        GlyphLooks looks(extraction, *text, images, seconds, accessibilityOf(context).shake,
                         highContrast ? std::optional(uiTextBackground(context, entity, clear))
                                      : std::nullopt);
        if (const UiLinks* const links = context.tryGet<const UiLinks>(entity)) {
            looks.hoverLink(links->hovered, links->hoverColor);
        }
        for (const renderer::PositionedGlyph& glyph : layout.glyphs) {
            const GlyphLook look = looks.next(glyph.source);
            renderer::SpriteDrawItem item = glyphSprite(extraction, glyph, look);
            if (item.texture == rhi::TextureHandle{}) {
                continue;
            }
            item.sortDepth = depth + 1.0F;
            pushUiQuad(sprites, resolved, origin + glyph.min + look.offset, glyph.max - glyph.min, item);
        }
    }
    if (!sprites.empty()) {
        Mat4 world{1.0F};
        world[3] = Vec4{size * 0.5F, 0.0F, 1.0F};
        extraction.packet.uiView = renderer::renderView(
            renderer::Camera{.projection = Orthographic{.height = size.y}}, world, screen.outputSize,
            static_cast<f32>(context.resource<const Time>().elapsedSeconds()));
    }
}

// Every live particle as a sprite item: one culling test per emitter, on the box around its particles.
void extractParticles(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_SCOPE("Particles");
    const f32 pixelsPerUnit = snapPixelsPerUnit(context);
    for (const auto& [entity, emitter, global] :
         context.view<const ParticleEmitter, const GlobalTransform>()) {
        if (emitter.particles.empty() || !emitter.texture.isReady()) {
            continue;
        }
        const u32 renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity));
        const f32 z = global.matrix[3].z;
        // A turning square reaches as far as its diagonal.
        const bool turns = emitter.startAngle != 0.0F || emitter.startAngleJitter != 0.0F ||
                           emitter.angularVelocity != 0.0F || emitter.angularVelocityJitter != 0.0F;
        const f32 reach = emitter.largestSize() * (turns ? std::numbers::sqrt2_v<f32> : 1.0F) * 0.5F;
        Aabb box = emptyBox();
        for (const Particle& particle : emitter.particles) {
            const Vec3 at = emitter.localSpace ? Vec3{global.matrix * Vec4{particle.position, 0.0F, 1.0F}}
                                               : Vec3{particle.position, z};
            grow(box, at);
        }
        box.min -= Vec3{reach, reach, 0.0F};
        box.max += Vec3{reach, reach, 0.0F};
        if (!seenByAnyView(box, extraction.viewBounds)) {
            extraction.culledSprites += emitter.particles.size();
            continue;
        }
        const rhi::TextureHandle texture = emitter.texture.get().handle();
        const assets::TextureSampling sampling = emitter.texture.get().sampling();
        const bool snapping = emitter.snapToPixels && pixelsPerUnit > 0.0F;
        for (const Particle& particle : emitter.particles) {
            const f32 t = particle.age / particle.lifetime;
            extraction.packet.sprites.push_back({
                .size = Vec2{emitter.sizeAt(t)},
                .tint = emitter.colorAt(t),
                .texture = texture,
                .sampling = sampling,
                .blend = emitter.blend,
                .layer = emitter.layer,
                .renderLayers = renderLayers,
                .sortDepth = emitter.sortDepth,
                .emissive = emitter.emissive,
            });
            // The matrix is written where it lies, not built apart and copied in: there are thousands of
            // these (benchmarks/scene/particles_bench.cpp).
            Mat4& world = extraction.packet.sprites.back().world;
            world[3] =
                emitter.localSpace ? Vec4{particle.position, 0.0F, 1.0F} : Vec4{particle.position, z, 1.0F};
            if (particle.angle != 0.0F) {
                const f32 cosine = std::cos(particle.angle);
                const f32 sine = std::sin(particle.angle);
                world[0] = Vec4{cosine, sine, 0.0F, 0.0F};
                world[1] = Vec4{-sine, cosine, 0.0F, 0.0F};
            }
            if (emitter.localSpace) {
                world = global.matrix * world;
            }
            if (snapping) {
                world = snapToPixels(world, pixelsPerUnit);
            }
        }
    }
}

// Feeds `value`'s bits into the hash `hash` (FNV-1a over 32-bit words).
u64 hashed(u64 hash, f32 value) noexcept {
    return (hash ^ std::bit_cast<u32>(value)) * 0x100000001B3ULL;
}

// What the GPU curves of `emitter` are made from: its size, color and speed over life. Never 0, which a new
// pool has.
u64 gpuCurvesTag(const ParticleEmitter& emitter) noexcept {
    u64 hash = 0xCBF29CE484222325ULL;
    for (const f32 value : {emitter.startSize, emitter.endSize, emitter.startColor.r, emitter.startColor.g,
                            emitter.startColor.b, emitter.startColor.a, emitter.endColor.r,
                            emitter.endColor.g, emitter.endColor.b, emitter.endColor.a}) {
        hash = hashed(hash, value);
    }
    const auto keyed = [&](f32 time, Ease ease) {
        hash = hashed(hashed(hash, time), static_cast<f32>(ease));
    };
    for (const CurveKey<f32>& key : emitter.sizeOverLife) {
        keyed(key.time, key.ease);
        hash = hashed(hash, key.value);
    }
    hash = hashed(hash, -1.0F); // so a key cannot move from one curve to the next unseen
    for (const CurveKey<Color>& key : emitter.colorOverLife) {
        keyed(key.time, key.ease);
        for (const f32 channel : {key.value.r, key.value.g, key.value.b, key.value.a}) {
            hash = hashed(hash, channel);
        }
    }
    hash = hashed(hash, -1.0F);
    for (const CurveKey<f32>& key : emitter.speedOverLife) {
        keyed(key.time, key.ease);
        hash = hashed(hash, key.value);
    }
    return hash | 1U;
}

// Every emitter on the GPU (ADR-0043) as one GpuParticleDrawItem, with its pool and what the last particle
// update spawned and stepped; a frame without one only draws. They are not culled, since only the GPU knows
// where their particles are; what is left of their particles on the CPU is drawn by extractParticles().
void extractGpuParticles(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_SCOPE("Particles");
    renderer::GpuParticlePoolCache* const pools = extraction.gpuParticles;
    if (pools == nullptr) {
        return;
    }
    pools->beginFrame();
    const u64 frame = context.resource<const Time>().frame();
    for (const auto& [entity, emitter, global] :
         context.view<const ParticleEmitter, const GlobalTransform>()) {
        if (!emitter.onGpu || !emitter.texture.isReady()) {
            continue;
        }
        renderer::GpuParticlePool* const pool = pools->acquire(
            {.scope = &extraction, .owner = std::hash<ecs::Entity>{}(entity)}, emitter.maxParticles);
        if (pool == nullptr) {
            continue; // logged by the cache
        }
        if (const u64 tag = gpuCurvesTag(emitter); pool->curvesTag() != tag) {
            pool->setCurves(renderer::bakeGpuParticleCurves([&](f32 life) {
                                return renderer::GpuParticleCurveSample{.color = emitter.colorAt(life),
                                                                        .size = emitter.sizeAt(life),
                                                                        .speed = emitter.speedAt(life)};
                            }),
                            tag);
        }
        const bool stepped = emitter.gpuFrame == frame;
        // World-space particles are placed by their own positions, at the emitter's depth; local-space ones
        // by the emitter's matrix, as extractParticles() places them.
        Mat4 world{1.0F};
        if (emitter.localSpace) {
            world = global.matrix;
        } else {
            world[3].z = global.matrix[3].z;
        }
        extraction.packet.gpuParticles.push_back({
            .pool = pool,
            .emission = {.spawnCount = stepped ? emitter.gpuSpawns : 0,
                         .deltaTime = stepped ? emitter.gpuSeconds : 0.0F,
                         .seed = emitter.gpuSeed,
                         .origin = emitter.localSpace ? Vec2{0.0F} : Vec2{global.matrix[3]},
                         .turn =
                             emitter.localSpace ? 0.0F : std::atan2(global.matrix[0][1], global.matrix[0][0]),
                         .lifetime = emitter.lifetime,
                         .lifetimeJitter = emitter.lifetimeJitter,
                         .speed = emitter.speed,
                         .speedJitter = emitter.speedJitter,
                         .direction = emitter.direction,
                         .spread = emitter.spread,
                         .spawnArea = emitter.spawnArea,
                         .gravity = emitter.gravity,
                         .drag = emitter.drag,
                         .startAngle = emitter.startAngle,
                         .startAngleJitter = emitter.startAngleJitter,
                         .angularVelocity = emitter.angularVelocity,
                         .angularVelocityJitter = emitter.angularVelocityJitter},
            .world = world,
            .texture = emitter.texture.get().handle(),
            .sampling = emitter.texture.get().sampling(),
            .blend = emitter.blend,
            .layer = emitter.layer,
            .renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity)),
        });
    }
}

// The scene's post-processing, as it is, without its effects when RenderExtraction::postEffects is off.
void extractPostProcess(ecs::SystemContext& context, RenderExtraction& extraction) {
    if (const PostProcess* const post = context.tryResource<const PostProcess>()) {
        extraction.packet.post = *post;
    }
    if (!extraction.postEffects) {
        renderer::PostProcess& effects = extraction.packet.post;
        effects.bloom.enabled = false;
        effects.colorGrade.enabled = false;
        effects.vignette.enabled = false;
        effects.aberration.enabled = false;
        effects.distortion.enabled = false;
    }
    // The fade of a scene change, unless the game's own covers more.
    if (const SceneFade* const fade = context.tryResource<const SceneFade>();
        fade != nullptr && fade->amount > extraction.packet.post.fade.amount) {
        extraction.packet.post.fade = {.color = fade->color,
                                       .amount = fade->amount,
                                       .shape = screenFadeShape(fade->shape),
                                       .uncover = fade->uncover,
                                       .direction = fade->direction,
                                       .center = fade->center,
                                       .softness = fade->softness,
                                       .picture = fade->picture,
                                       .pictureSrgb = fade->pictureSrgb};
    }
    const AccessibilitySettings& access = accessibilityOf(context);
    if (!access.lensEffects) {
        extraction.packet.post.aberration.enabled = false;
        extraction.packet.post.distortion.enabled = false;
    }
    // The player's correction, unless the game simulates a deficiency itself.
    renderer::ColorVision& vision = extraction.packet.post.colorVision;
    if (access.colorblind >= kColorblindProtanopia && access.colorblind <= kColorblindTritanopia &&
        !vision.enabled) {
        vision = {.enabled = true,
                  .kind = static_cast<renderer::ColorVisionKind>(access.colorblind - kColorblindProtanopia),
                  .correct = true,
                  .strength = access.colorblindStrength};
    }
}

// The edges of every visible LightOccluder2D, in world units.
void gatherOccluderEdges(ecs::SystemContext& context, std::vector<OccluderEdge>& edges) {
    edges.clear();
    for (const auto& [entity, occluder, global] :
         context.view<const LightOccluder2D, const GlobalTransform>()) {
        const usize count = occluder.points.size();
        if (!occluder.visible || count < 2) {
            continue;
        }
        const auto world = [&](usize index) {
            return Vec2{global.matrix * Vec4{occluder.points[index], 0.0F, 1.0F}};
        };
        const usize last = occluder.closed && count > 2 ? count : count - 1;
        for (usize each = 0; each < last; ++each) {
            edges.push_back({.a = world(each), .b = world((each + 1) % count)});
        }
    }
}

// Adds `light` as the part of its square it reaches past the occluders (ADR-0047): once from its center for
// a hard shadow, or from `samples` points of a source of `softness` with a share of the color each. False,
// adding nothing, when no occluder edge reaches its square: it is then a whole square like any light.
bool addShadowedLight(RenderExtraction& extraction, const renderer::LightDrawItem& light, f32 softness,
                      u32 samples) {
    const Vec2 center{light.position};
    const Vec2 low = center - Vec2{light.radius};
    const Vec2 high = center + Vec2{light.radius};
    extraction.lightEdges.clear();
    for (const OccluderEdge& edge : extraction.occluderEdges) {
        if (std::max(edge.a.x, edge.b.x) >= low.x && std::min(edge.a.x, edge.b.x) <= high.x &&
            std::max(edge.a.y, edge.b.y) >= low.y && std::min(edge.a.y, edge.b.y) <= high.y) {
            extraction.lightEdges.push_back(edge);
        }
    }
    if (extraction.lightEdges.empty()) {
        return false;
    }
    // The source stays well inside the square, so every sample lights from inside it.
    softness = std::clamp(softness, 0.0F, light.radius * 0.5F);
    const u32 count = softness > 0.0F ? std::clamp(samples, 1U, kMaxShadowSamples) : 1U;
    renderer::LightDrawItem share = light;
    share.color /= static_cast<f32>(count);
    renderer::FramePacket& packet = extraction.packet;
    for (u32 each = 0; each < count; ++each) {
        const usize first = packet.lightAreaVertices.size();
        lightVisibility(shadowSamplePoint(center, softness, each, count),
                        {.center = center, .radius = light.radius}, extraction.lightEdges,
                        packet.lightAreaVertices, extraction.visibility);
        const usize added = packet.lightAreaVertices.size() - first;
        if (added > 0) {
            packet.lightAreas.push_back({.light = share,
                                         .firstVertex = static_cast<u32>(first),
                                         .vertexCount = static_cast<u32>(added)});
        }
    }
    return true;
}

// The ambient light, and every visible PointLight2D that reaches a view, flickered and scaled, a light with
// shadows as the part of its square it reaches. Nothing when the ambient light is switched off.
void extractLights(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_SCOPE("Lights");
    if (extraction.toolView && !extraction.toolView->lit) {
        return; // a tool looks at the scene unlit
    }
    u32 shadowSamples = AmbientLight{}.shadowSamples;
    if (const AmbientLight* const ambient = context.tryResource<const AmbientLight>()) {
        if (!ambient->enabled) {
            return;
        }
        extraction.packet.ambient = ambient->color;
        extraction.packet.lightScale = ambient->bufferScale;
        extraction.packet.showLightBuffer = ambient->showBuffer;
        extraction.packet.lightPixelsPerUnit = ambient->pixelated ? snapPixelsPerUnit(context) : 0.0F;
        extraction.packet.lightBands = ambient->bands;
        extraction.packet.lightDither = ambient->dither;
        shadowSamples = ambient->shadowSamples;
    }
    const f64 seconds = context.resource<const Time>().elapsedSeconds();
    bool gathered = false; // the occluders, once a frame with a light that casts shadows
    for (const auto& [entity, light, global] : context.view<const PointLight2D, const GlobalTransform>()) {
        if (!light.visible) {
            continue;
        }
        const f32 scale =
            std::max(math::length(Vec3{global.matrix[0]}), math::length(Vec3{global.matrix[1]}));
        const f32 radius = light.radius * scale;
        const f32 intensity = light.intensity * flickerFactor(light, entity.index(), seconds);
        if (!(radius > 0.0F) || !(intensity > 0.0F)) {
            continue; // nothing to add; also leaves out NaN
        }
        const Vec3 position{global.matrix[3]};
        const Vec3 reach{radius, radius, 0.0F};
        if (!seenByAnyView({.min = position - reach, .max = position + reach}, extraction.viewBounds)) {
            ++extraction.culledLights;
            continue;
        }
        const renderer::LightDrawItem item{.position = position,
                                           .radius = radius,
                                           .color =
                                               Vec3{light.color.r, light.color.g, light.color.b} * intensity,
                                           .falloff = std::max(light.falloff, kMinLightFalloff),
                                           .height = std::max(light.height, 0.0F) * radius};
        if (light.shadows) {
            if (!gathered) {
                gatherOccluderEdges(context, extraction.occluderEdges);
                gathered = true;
            }
            if (addShadowedLight(extraction, item, light.shadowSoftness * scale, shadowSamples)) {
                continue;
            }
        }
        extraction.packet.lights.push_back(item);
    }
}

// A view for each Camera with a GlobalTransform, into the main scene target of `targetSize` or the camera's
// own.
void extractCameras(ecs::SystemContext& context, RenderExtraction& extraction, UVec2 targetSize, f32 time) {
    const f32 pixelsPerUnit = snapPixelsPerUnit(context);
    const AccessibilitySettings access = accessibilityOf(context);
    for (const auto& [entity, camera, global] : context.view<const Camera, const GlobalTransform>()) {
        UVec2 size = targetSize;
        if (!camera.target.isNull()) {
            const renderer::FrameTarget* target =
                extraction.renderer != nullptr ? extraction.renderer->renderTarget(camera.target) : nullptr;
            if (target == nullptr) {
                continue;
            }
            size = target->size;
        }
        const bool snap = pixelsPerUnit > 0.0F && std::holds_alternative<Orthographic>(camera.projection);
        // A CameraZoom changes how much the view shows, not the Camera component.
        renderer::Camera zoomed;
        const renderer::Camera* shown = &camera;
        if (const CameraZoom* const zoom = context.tryGet<const CameraZoom>(entity)) {
            if (const auto* ortho = std::get_if<Orthographic>(&camera.projection)) {
                zoomed = camera;
                std::get<Orthographic>(zoomed.projection).height =
                    zoomedHeight(ortho->height, zoom->current, zoom->wholePixels,
                                 static_cast<f32>(size.y) * camera.viewport.size.y, pixelsPerUnit);
                shown = &zoomed;
            }
        }
        // Limits and shake move only the view: the camera's Transform stays as the game set it.
        Mat4 shaken = global.matrix;
        if (const CameraLimits* const limits = context.tryGet<const CameraLimits>(entity)) {
            if (const auto* ortho = std::get_if<Orthographic>(&shown->projection)) {
                const Vec2 pixels = Vec2{size} * camera.viewport.size;
                const f32 aspect = pixels.y > 0.0F ? pixels.x / pixels.y : 1.0F;
                const Vec2 halfView{0.5F * ortho->height * aspect, 0.5F * ortho->height};
                const Vec2 center = limitView(Vec2{shaken[3]}, halfView, limits->min, limits->max);
                shaken[3].x = center.x;
                shaken[3].y = center.y;
            }
        }
        if (const CameraShake* const shake = context.tryGet<const CameraShake>(entity);
            shake != nullptr && shake->trauma > 0.0F && access.shake > 0.0F) {
            const ShakeOffset offset = shakeOffset(*shake);
            Transform local{.position = {offset.offset * access.shake, 0.0F}};
            local.setRotation2D(offset.roll * access.shake);
            shaken = shaken * local.matrix();
        }
        const Mat4 world = snap ? snapToPixels(shaken, pixelsPerUnit) : shaken;
        extraction.packet.views.push_back(renderer::renderView(*shown, world, size, time));
        extraction.viewBounds.push_back(viewBounds(extraction.packet.views.back().camera));
        extraction.viewCameras.push_back(entity);
    }
}

} // namespace

void renderExtractionSystem(ecs::SystemContext& context) {
    RenderExtraction& extraction = context.resource<RenderExtraction>();
    extraction.packet.clear();
    extraction.viewBounds.clear();
    extraction.viewCameras.clear();
    extraction.culledSprites = 0;
    extraction.culledLights = 0;
    extraction.culledMeshes = 0;
    extraction.culledChunks = 0;
    extraction.builtChunks = 0;
    if (extraction.chunkMeshes != nullptr) {
        extraction.chunkMeshes->beginFrame();
    }
    extractPostProcess(context, extraction); // it needs no camera
    // Debug lines live for one frame: they are taken into the packet (when it is rendered) and cleared, those
    // over the scene and those under it.
    const auto takeLines = [&](renderer::DebugDrawList& debug, std::vector<renderer::DebugVertex>& into) {
        if (extraction.targetSize.x != 0 && extraction.targetSize.y != 0) {
            const std::span<const renderer::DebugVertex> lines = debug.vertices();
            into.insert(into.end(), lines.begin(), lines.end());
        }
        debug.clear();
    };
    if (auto* debug = context.tryResource<renderer::DebugDrawList>()) {
        takeLines(*debug, extraction.packet.debugLines);
    }
    if (auto* underlay = context.tryResource<renderer::DebugUnderlay>()) {
        takeLines(underlay->lines, extraction.packet.debugUnderlay);
    }
    const UVec2 targetSize = extraction.targetSize;
    if (targetSize.x == 0 || targetSize.y == 0) {
        return;
    }

    const auto time = static_cast<f32>(context.resource<const Time>().elapsedSeconds());
    const f32 pixelsPerUnit = snapPixelsPerUnit(context);
    const AccessibilitySettings access = accessibilityOf(context);
    if (extraction.toolView) {
        // A tool looks around in the scene: its view is the only one.
        renderer::Camera camera = extraction.toolView->camera;
        camera.target = {};
        extraction.packet.views.push_back(
            renderer::renderView(camera, extraction.toolView->world, targetSize, time));
        extraction.viewBounds.push_back(viewBounds(extraction.packet.views.back().camera));
        extraction.viewCameras.emplace_back();
    } else {
        extractCameras(context, extraction, targetSize, time);
    }
    if (!extraction.toolView || extraction.toolView->showUi) {
        extractUi(context, extraction);
    }
    if (extraction.viewBounds.empty()) {
        return;
    }

    // Sprites mostly share textures: the last texture asset resolved in this pass is remembered, so a run of
    // sprites with the same one asks the registry once (#339). It is compared as an asset, registry and slot,
    // since the sprites of two registries can have the same slot.
    const assets::Asset<renderer::Texture>* lastAsset = nullptr;
    rhi::TextureHandle lastTexture{};
    assets::TextureSampling lastSampling{};
    for (const auto& [entity, sprite, global] : context.view<const SpriteRenderer, const GlobalTransform>()) {
        if (!sprite.visible || context.has<UiRect>(entity)) {
            continue;
        }
        rhi::TextureHandle texture{};
        assets::TextureSampling sampling{};
        if (sprite.renderTarget.isNull() && lastAsset != nullptr && sprite.texture == *lastAsset) {
            texture = lastTexture;
            sampling = lastSampling;
        } else if (!sprite.renderTarget.isNull()) {
            const renderer::FrameTarget* const target =
                extraction.renderer != nullptr ? extraction.renderer->renderTarget(sprite.renderTarget)
                                               : nullptr;
            if (target == nullptr) {
                continue; // destroyed, or no renderer to resolve it
            }
            texture = target->texture;
        } else if (sprite.texture.isReady()) {
            texture = sprite.texture.get().handle();
            sampling = sprite.texture.get().sampling();
            lastAsset = &sprite.texture;
            lastTexture = texture;
            lastSampling = sampling;
        } else {
            continue;
        }
        const Mat4 world =
            pixelsPerUnit > 0.0F ? snapSpriteToPixels(sprite, global.matrix, pixelsPerUnit) : global.matrix;
        const YSort* const ySort = context.tryGet<const YSort>(entity);
        const f32 sortDepth =
            ySort != nullptr ? ySortDepth(global.matrix[3].y + ySort->offset) : sprite.sortDepth;
        const u32 renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity));
        if (const SpriteDeform* const deform = context.tryGet<const SpriteDeform>(entity)) {
            if (!addDeformedSprite(extraction, sprite, *deform, world, texture, sampling, sortDepth,
                                   renderLayers, flashAt(sprite.flash, access.flash))) {
                ++extraction.culledSprites;
            }
            continue;
        }
        if (!seenByAnyView(spriteBounds(sprite, world), extraction.viewBounds)) {
            ++extraction.culledSprites;
            continue;
        }
        extraction.packet.sprites.push_back({
            .world = world,
            .uv = sprite.uv,
            .size = sprite.size,
            .pivot = sprite.pivot,
            .tint = sprite.tint,
            .flash = flashAt(sprite.flash, access.flash),
            .texture = texture,
            .sampling = sampling,
            .normalMap = sprite.normalMap.isReady() ? sprite.normalMap.get().handle() : rhi::TextureHandle{},
            .blend = sprite.blend,
            .material = sprite.material.isReady() ? &sprite.material.get() : nullptr,
            .layer = sprite.layer,
            .renderLayers = renderLayers,
            .sortDepth = sortDepth,
            .emissive = sprite.emissive,
        });
    }

    extractLights(context, extraction);
    extractTexts(context, extraction);
    extractParticles(context, extraction);
    extractGpuParticles(context, extraction);
    if (extraction.chunkMeshes != nullptr) {
        extractTilemaps(context, extraction, pixelsPerUnit);
    }
}

} // namespace teserra::scene
