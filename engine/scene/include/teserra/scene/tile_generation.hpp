#pragma once

// Maps made from rules and a seed (docs/architecture/renderer.md#generated-maps, #1033). A generator gives a
// TileLayout, which says what kind of ground each cell is, and paintTileLayout() turns the kinds into tiles
// or terrains, so the rules know no tileset. The same rules and seed give the same layout on every platform:
// everything is worked out in whole numbers. Portable like the tilemap.
//
//   // Water below 0.4, grass up to 0.7, rock above.
//   const TileLayout land = noiseLayout({.min = {0, 0}, .max = {127, 127}}, {.limits = {0.4F, 0.7F}}, seed);
//   const TileBrush brushes[] = {{.terrain = &water}, {.terrain = &grass}, {.tile = kRock}};
//   paintTileLayout(layer, land, brushes, terrains);

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tile_regions.hpp>
#include <teserra/scene/tilemap.hpp>

#include <span>
#include <vector>

namespace teserra::scene {

/// What kind of ground each cell of an area is: a number from 0, to which the brushes of paintTileLayout()
/// give a meaning.
class TileLayout {
public:
    /// Every cell of `area` is of the kind `kind`.
    explicit TileLayout(const TileRect& area, u8 kind = 0);

    /// The cells it covers.
    [[nodiscard]] const TileRect& area() const noexcept { return m_area; }
    /// The kind of `cell`, which must be in area() (asserted).
    [[nodiscard]] u8 at(IVec2 cell) const { return m_kinds[index(cell)]; }
    /// Makes `cell`, which must be in area() (asserted), of the kind `kind`.
    void set(IVec2 cell, u8 kind) { m_kinds[index(cell)] = kind; }

    /// Whether the two cover the same cells with the same kinds.
    friend bool operator==(const TileLayout&, const TileLayout&) = default;

private:
    [[nodiscard]] usize index(IVec2 cell) const;

    TileRect m_area;
    std::vector<u8> m_kinds;
};

/// Rules for land that flows from one kind of ground into the next: lakes, islands, forests, caves.
struct TileNoise {
    /// How large the largest shapes are, about, in cells; at least 1.
    i32 size = 16;
    /// How many layers of detail there are, each half as large and half as strong as the one before; at least
    /// 1. More make the borders rougher.
    i32 detail = 3;
    /// Where one kind ends and the next begins, from 0 to 1 and ascending: a cell whose noise is below the
    /// first is of kind 0, below the second of kind 1, and so on. Half of a large area is below 0.5.
    std::vector<f32> limits{0.5F};
};

/// Land by the rules `noise`. A cell's kind depends on the rules, the seed and its coordinates only, so areas
/// side by side, made one after the other, fit together.
[[nodiscard]] TileLayout noiseLayout(const TileRect& area, const TileNoise& noise, u64 seed);

/// Rules for rooms with corridors between them.
struct TileRooms {
    /// How many rooms to place; fewer when no more fit.
    i32 count = 8;
    /// The smallest width and height of a room, in cells; at least 1.
    IVec2 minSize{4};
    /// The largest width and height of a room; not below `minSize`.
    IVec2 maxSize{10};
    /// How many cells of rock are left between two rooms, and between a room and the edge of the area.
    i32 gap = 1;
    /// How wide the corridors are, in cells; at least 1.
    i32 corridorWidth = 1;
};

/// The kind of the cells of a RoomLayout that are neither room nor corridor.
inline constexpr u8 kRoomRock = 0;
/// The kind of the cells of rooms and corridors.
inline constexpr u8 kRoomFloor = 1;

/// Rooms and the corridors between them.
struct RoomLayout {
    /// The cells: kRoomRock and kRoomFloor.
    TileLayout layout;
    /// The rooms, in the order they were placed, to put an entrance, enemies or loot in.
    std::vector<TileRect> rooms;
};

/// Rooms by the rules `rules` that do not overlap, each with a corridor to the nearest of those before it, so
/// that every room can be reached from every other. For grids of squares, diamonds and hexagons; in a
/// staggered one the cells of a row touch only at their corners.
[[nodiscard]] RoomLayout roomLayout(const TileRect& area, const TileRooms& rules, u64 seed);

/// Paints every cell of `layout` with the brush of its kind, as paintTile() does with `terrains`. A kind
/// without a brush leaves the cells as they are.
void paintTileLayout(TilemapLayer& layer, const TileLayout& layout, std::span<const TileBrush> brushes,
                     std::span<const Terrain> terrains = {});

} // namespace teserra::scene
