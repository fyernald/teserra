#include <teserra/scene/tile_generation.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/random.hpp>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

namespace teserra::scene {

namespace {

// Noise is worked out in 16.16 fixed point: from 0 up to kOne, which stands for 1.
constexpr i64 kOne = 1 << 16;

// The random height, 0 up to kOne, of a corner of the grid of a layer of noise (the finalizer of SplitMix64
// over the seed and the corner's coordinates).
i64 cornerHeight(u64 seed, i64 x, i64 y) noexcept {
    const auto mixed = [](u64 bits) {
        bits = (bits ^ (bits >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        bits = (bits ^ (bits >> 27U)) * 0x94D049BB133111EBULL;
        return bits ^ (bits >> 31U);
    };
    const u64 column = mixed(seed + (static_cast<u64>(x) * 0x9E3779B97F4A7C15ULL));
    return static_cast<i64>(mixed(column + (static_cast<u64>(y) * 0xD1B54A32D192ED03ULL)) >> 48U);
}

i64 floorDiv(i64 value, i64 by) noexcept {
    return value >= 0 ? value / by : -((-value - 1) / by) - 1;
}

// From `from` to `to` as `part` goes from 0 to kOne.
i64 between(i64 from, i64 to, i64 part) noexcept {
    return from + (((to - from) * part) / kOne);
}

// One layer of noise at a cell: heights at the corners of squares of `size` cells, and smooth between them.
i64 noiseAt(u64 seed, IVec2 cell, i64 size) noexcept {
    const i64 left = floorDiv(cell.x, size);
    const i64 bottom = floorDiv(cell.y, size);
    // 3t^2 - 2t^3, which is level at both ends, so squares meet without a crease.
    const auto smooth = [size](i64 offset) {
        const i64 part = offset * kOne / size;
        return part * part / kOne * (3 * kOne - 2 * part) / kOne;
    };
    const i64 across = smooth(cell.x - left * size);
    const i64 up = smooth(cell.y - bottom * size);
    const i64 low = between(cornerHeight(seed, left, bottom), cornerHeight(seed, left + 1, bottom), across);
    const i64 high =
        between(cornerHeight(seed, left, bottom + 1), cornerHeight(seed, left + 1, bottom + 1), across);
    return between(low, high, up);
}

IVec2 centerOf(const TileRect& room) noexcept {
    return room.min + (room.max - room.min) / 2;
}

bool overlap(const TileRect& a, const TileRect& b) noexcept {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y;
}

// Makes the cells of `rect` that are in the layout floor.
void dig(TileLayout& layout, const TileRect& rect) {
    const TileRect& area = layout.area();
    for (i32 y = std::max(rect.min.y, area.min.y); y <= std::min(rect.max.y, area.max.y); ++y) {
        for (i32 x = std::max(rect.min.x, area.min.x); x <= std::min(rect.max.x, area.max.x); ++x) {
            layout.set({x, y}, kRoomFloor);
        }
    }
}

// Digs a corridor along one axis, `width` cells wide round the line from `from` to `to`.
void digCorridor(TileLayout& layout, IVec2 from, IVec2 to, i32 width) {
    TileRect corridor = TileRect::between(from, to);
    corridor.min -= IVec2{(width - 1) / 2};
    corridor.max += IVec2{width / 2};
    dig(layout, corridor);
}

} // namespace

TileLayout::TileLayout(const TileRect& area, u8 kind)
    : m_area(area) {
    if (area.max.x >= area.min.x && area.max.y >= area.min.y) {
        const auto width = static_cast<usize>(static_cast<i64>(area.max.x) - area.min.x + 1);
        const auto height = static_cast<usize>(static_cast<i64>(area.max.y) - area.min.y + 1);
        m_kinds.assign(width * height, kind);
    }
}

usize TileLayout::index(IVec2 cell) const {
    TESERRA_ASSERT(m_area.contains(cell), "Cell ({}, {}) is outside the layout", cell.x, cell.y);
    const auto width = static_cast<usize>(static_cast<i64>(m_area.max.x) - m_area.min.x + 1);
    return (static_cast<usize>(static_cast<i64>(cell.y) - m_area.min.y) * width) +
           static_cast<usize>(static_cast<i64>(cell.x) - m_area.min.x);
}

TileLayout noiseLayout(const TileRect& area, const TileNoise& noise, u64 seed) {
    TESERRA_ASSERT(noise.size >= 1 && noise.detail >= 1, "Noise needs a size and a layer of detail");
    TESERRA_ASSERT(std::ranges::is_sorted(noise.limits), "The limits between kinds of ground must ascend");
    TESERRA_ASSERT(noise.limits.size() <= std::numeric_limits<u8>::max(), "A layout has up to 256 kinds");
    // A layer finer than a cell has nothing to add.
    std::vector<i64> sizes;
    for (i64 size = noise.size; size >= 1 && std::cmp_less(sizes.size(), noise.detail); size /= 2) {
        sizes.push_back(size);
    }
    const Random random{seed};
    std::vector<u64> seeds;
    seeds.reserve(sizes.size());
    for (usize layer = 0; layer < sizes.size(); ++layer) {
        seeds.push_back(random.stream(layer).nextU64());
    }

    TileLayout layout(area);
    for (i32 y = area.min.y; y <= area.max.y; ++y) {
        for (i32 x = area.min.x; x <= area.max.x; ++x) {
            i64 sum = 0;
            i64 most = 0;
            for (usize layer = 0; layer < sizes.size(); ++layer) {
                const i64 strength = i64{1} << (sizes.size() - 1 - layer);
                sum += noiseAt(seeds[layer], {x, y}, sizes[layer]) * strength;
                most += kOne * strength;
            }
            const auto height = static_cast<f32>(static_cast<f64>(sum) / static_cast<f64>(most));
            const auto above = std::ranges::upper_bound(noise.limits, height);
            layout.set({x, y}, static_cast<u8>(above - noise.limits.begin()));
        }
    }
    return layout;
}

RoomLayout roomLayout(const TileRect& area, const TileRooms& rules, u64 seed) {
    TESERRA_ASSERT(rules.minSize.x >= 1 && rules.minSize.y >= 1 && rules.maxSize.x >= rules.minSize.x &&
                       rules.maxSize.y >= rules.minSize.y,
                   "The sizes of rooms go from at least 1 up to the largest");
    TESERRA_ASSERT(rules.gap >= 0 && rules.corridorWidth >= 1, "Corridors are at least one cell wide");
    // Tries at a place for each room before the area counts as full.
    constexpr int kTries = 30;
    Random random{seed};
    RoomLayout result{.layout = TileLayout(area, kRoomRock), .rooms = {}};
    const TileRect inner{.min = area.min + IVec2{rules.gap}, .max = area.max - IVec2{rules.gap}};
    const IVec2 most{std::min(rules.maxSize.x, inner.max.x - inner.min.x + 1),
                     std::min(rules.maxSize.y, inner.max.y - inner.min.y + 1)};
    if (most.x < rules.minSize.x || most.y < rules.minSize.y) {
        return result; // not even the smallest room fits
    }
    for (i32 wanted = 0; wanted < rules.count; ++wanted) {
        for (int attempt = 0; attempt < kTries; ++attempt) {
            const i32 width = random.range(rules.minSize.x, most.x);
            const i32 height = random.range(rules.minSize.y, most.y);
            const i32 x = random.range(inner.min.x, inner.max.x - width + 1);
            const i32 y = random.range(inner.min.y, inner.max.y - height + 1);
            const TileRect room{.min = {x, y}, .max = {x + width - 1, y + height - 1}};
            const TileRect apart{.min = room.min - IVec2{rules.gap}, .max = room.max + IVec2{rules.gap}};
            if (std::ranges::any_of(result.rooms, [&](const TileRect& r) { return overlap(apart, r); })) {
                continue;
            }
            dig(result.layout, room);
            if (!result.rooms.empty()) {
                const IVec2 to = centerOf(room);
                const auto distance = [to](const TileRect& other) {
                    const IVec2 way = centerOf(other) - to;
                    return std::abs(way.x) + std::abs(way.y);
                };
                const IVec2 from = centerOf(*std::ranges::min_element(result.rooms, {}, distance));
                const IVec2 corner = random.chance(0.5F) ? IVec2{to.x, from.y} : IVec2{from.x, to.y};
                digCorridor(result.layout, from, corner, rules.corridorWidth);
                digCorridor(result.layout, corner, to, rules.corridorWidth);
            }
            result.rooms.push_back(room);
            break;
        }
    }
    return result;
}

void paintTileLayout(TilemapLayer& layer, const TileLayout& layout, std::span<const TileBrush> brushes,
                     std::span<const Terrain> terrains) {
    const TileRect& area = layout.area();
    for (i32 y = area.min.y; y <= area.max.y; ++y) {
        for (i32 x = area.min.x; x <= area.max.x; ++x) {
            if (const u8 kind = layout.at({x, y}); kind < brushes.size()) {
                paintTile(layer, {x, y}, brushes[kind], terrains);
            }
        }
    }
}

} // namespace teserra::scene
