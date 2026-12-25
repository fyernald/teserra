#include <teserra/scene/tilemap.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace teserra::scene {

namespace {

// Floor division by the chunk size, also for negative values.
i32 floorDivChunk(i32 value) noexcept {
    return value >= 0 ? value / kTilemapChunkSize : -((-value - 1) / kTilemapChunkSize) - 1;
}

u64 packChunk(IVec2 chunkCoord) noexcept {
    return (static_cast<u64>(static_cast<u32>(chunkCoord.x)) << 32U) | static_cast<u32>(chunkCoord.y);
}

usize tileIndex(IVec2 coord, IVec2 chunkCoord) noexcept {
    const i32 x = coord.x - (chunkCoord.x * kTilemapChunkSize);
    const i32 y = coord.y - (chunkCoord.y * kTilemapChunkSize);
    return (static_cast<usize>(y) * kTilemapChunkSize) + static_cast<usize>(x);
}

// Tile coordinates far outside any map are clamped, so float-to-int conversion stays defined.
constexpr f32 kCoordLimit = 1.0e9F;

i32 toCoord(f32 value) noexcept {
    return static_cast<i32>(std::clamp(std::floor(value), -kCoordLimit, kCoordLimit));
}

// The distance between neighboring cells of a staggered or hexagonal grid along x and y: on the stagger axis,
// half a box plus half a hexagon's side, so that every other row (column) overlaps the one before it.
Vec2 staggerStep(const TileGrid& grid, Vec2 tileSize) noexcept {
    const f32 side = grid.orientation == TileOrientation::Hexagonal ? grid.hexSideLength : 0.0F;
    return grid.staggerAxis == StaggerAxis::Y ? Vec2{tileSize.x, (tileSize.y + side) / 2.0F}
                                              : Vec2{(tileSize.x + side) / 2.0F, tileSize.y};
}

// How far `local` is from the center of cell `coord`, in the measure whose unit ball is the cell: the diamond
// of a staggered grid, or the distance for a hexagonal one (the nearest center, as Tiled picks).
f32 distanceToCell(const Tilemap& map, IVec2 coord, Vec2 local) noexcept {
    const Vec2 offset = local - map.tileCenter(coord);
    if (map.grid.orientation == TileOrientation::Hexagonal) {
        return (offset.x * offset.x) + (offset.y * offset.y);
    }
    return (std::abs(offset.x) / (map.tileSize.x / 2.0F)) + (std::abs(offset.y) / (map.tileSize.y / 2.0F));
}

} // namespace

bool TileGrid::isMoved(IVec2 cell) const noexcept {
    if (orientation != TileOrientation::Staggered && orientation != TileOrientation::Hexagonal) {
        return false;
    }
    const i32 index = staggerAxis == StaggerAxis::Y ? cell.y : cell.x;
    return ((index & 1) != 0) == (staggerIndex == StaggerIndex::Odd);
}

IVec2 chunkOf(IVec2 tile) noexcept {
    return {floorDivChunk(tile.x), floorDivChunk(tile.y)};
}

TilemapLayer::TilemapLayer(std::string name)
    : m_name(std::move(name)) {
}

TileId TilemapLayer::tile(IVec2 coord) const noexcept {
    const IVec2 chunkCoord = chunkOf(coord);
    const TilemapChunk* found = chunk(chunkCoord);
    return found != nullptr ? found->tiles[tileIndex(coord, chunkCoord)] : kNoTile;
}

void TilemapLayer::setTile(IVec2 coord, TileId tile) {
    const IVec2 chunkCoord = chunkOf(coord);
    const u64 key = packChunk(chunkCoord);
    auto it = m_chunks.find(key);
    if (it == m_chunks.end()) {
        if (tile == kNoTile) {
            return;
        }
        it = m_chunks.emplace(key, Entry{.coord = chunkCoord, .chunk = {}}).first;
    }
    TilemapChunk& target = it->second.chunk;
    TileId& slot = target.tiles[tileIndex(coord, chunkCoord)];
    if (slot == tile) {
        return;
    }
    if (slot == kNoTile) {
        ++target.tileCount;
    } else if (tile == kNoTile) {
        TESERRA_ASSERT(target.tileCount > 0, "Tile count of a chunk out of sync");
        --target.tileCount;
    }
    slot = tile;
    target.dirty = true;
    static std::atomic<u64> lastRevision{0}; // of every layer, as layers are copied and replaced
    target.revision = lastRevision.fetch_add(1, std::memory_order_relaxed) + 1;
    m_revision = target.revision;
}

const TilemapChunk* TilemapLayer::chunk(IVec2 chunkCoord) const noexcept {
    const auto it = m_chunks.find(packChunk(chunkCoord));
    return it != m_chunks.end() ? &it->second.chunk : nullptr;
}

usize TilemapLayer::dirtyChunkCount() const noexcept {
    return static_cast<usize>(
        std::ranges::count_if(m_chunks, [](const auto& entry) { return entry.second.chunk.dirty; }));
}

void TilemapLayer::clearDirty(IVec2 chunkCoord) noexcept {
    const auto it = m_chunks.find(packChunk(chunkCoord));
    if (it != m_chunks.end()) {
        it->second.chunk.dirty = false;
    }
}

TilemapLayer& Tilemap::addLayer(std::string name) {
    return layers.emplace_back(std::move(name));
}

TilemapLayer* Tilemap::findLayer(std::string_view name) noexcept {
    const auto it =
        std::ranges::find_if(layers, [name](const TilemapLayer& layer) { return layer.name() == name; });
    return it != layers.end() ? &*it : nullptr;
}

const TilemapLayer* Tilemap::findLayer(std::string_view name) const noexcept {
    const auto it =
        std::ranges::find_if(layers, [name](const TilemapLayer& layer) { return layer.name() == name; });
    return it != layers.end() ? &*it : nullptr;
}

TileBox Tilemap::tileBox(IVec2 coord) const noexcept {
    const Vec2 cell{coord};
    switch (grid.orientation) {
        case TileOrientation::Orthogonal:
            // From integer coordinates, so neighboring tiles share their edges exactly.
            return {.min = cell * tileSize, .max = Vec2{coord + IVec2{1}} * tileSize};
        case TileOrientation::Isometric: {
            const Vec2 min = Vec2{cell.x + cell.y, cell.y - cell.x} * (tileSize / 2.0F);
            return {.min = min, .max = min + tileSize};
        }
        case TileOrientation::Staggered:
        case TileOrientation::Hexagonal: {
            Vec2 min = cell * staggerStep(grid, tileSize);
            if (grid.isMoved(coord)) {
                min += grid.staggerAxis == StaggerAxis::Y ? Vec2{tileSize.x / 2.0F, 0.0F}
                                                          : Vec2{0.0F, tileSize.y / 2.0F};
            }
            return {.min = min, .max = min + tileSize};
        }
    }
    return {};
}

Vec2 Tilemap::tileCenter(IVec2 coord) const noexcept {
    const TileBox box = tileBox(coord);
    return (box.min + box.max) / 2.0F;
}

TileBox Tilemap::tileArtBox(IVec2 coord) const noexcept {
    const TileBox box = tileBox(coord);
    const Vec2 min = box.min + artOffset;
    // Without an art size the art is the box, whose max stays exact for neighbors to share.
    return {.min = min,
            .max = {artSize.x > 0.0F ? min.x + artSize.x : box.max.x + artOffset.x,
                    artSize.y > 0.0F ? min.y + artSize.y : box.max.y + artOffset.y}};
}

IVec2 Tilemap::tileCoordAt(Vec2 local) const noexcept {
    switch (grid.orientation) {
        case TileOrientation::Orthogonal:
            return {toCoord(local.x / tileSize.x), toCoord(local.y / tileSize.y)};
        case TileOrientation::Isometric: {
            // Inverts tileBox(): the box's corner is at ((x + y) / 2, (y - x) / 2) tiles, and the diamond's
            // left corner half a tile above it.
            const f32 across = 2.0F * local.x / tileSize.x;
            const f32 up = (2.0F * local.y / tileSize.y) - 1.0F;
            return {toCoord((across - up) / 2.0F), toCoord((across + up) / 2.0F)};
        }
        case TileOrientation::Staggered:
        case TileOrientation::Hexagonal:
            break;
    }
    // The cell whose box row (column) and position hold `local`, then the best of it and its neighbors: the
    // cells of neighboring rows overlap its box.
    const Vec2 step = staggerStep(grid, tileSize);
    IVec2 guess{toCoord(local.x / step.x), toCoord(local.y / step.y)};
    if (grid.isMoved(guess)) {
        if (grid.staggerAxis == StaggerAxis::Y) {
            guess.x = toCoord((local.x - (tileSize.x / 2.0F)) / step.x);
        } else {
            guess.y = toCoord((local.y - (tileSize.y / 2.0F)) / step.y);
        }
    }
    IVec2 best = guess;
    f32 bestDistance = distanceToCell(*this, guess, local);
    for (i32 dy = -1; dy <= 1; ++dy) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            const IVec2 coord = guess + IVec2{dx, dy};
            const f32 distance = distanceToCell(*this, coord, local);
            if (distance < bestDistance) {
                best = coord;
                bestDistance = distance;
            }
        }
    }
    return best;
}

} // namespace teserra::scene
