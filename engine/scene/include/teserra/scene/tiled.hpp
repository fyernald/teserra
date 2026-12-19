#pragma once

// Tiled maps in a scene (docs/architecture/renderer.md#tilemaps): a TiledMap's tile layers as a Tilemap, its
// tileset as a Tileset, and its objects' rectangles in the map's local space.
//
//   const Asset<TiledMap> level = app.assets().load<TiledMap>("assets://maps/level1.tmj");
//   Tileset tileset = *tilesetFromTiled(level.get().tilesets[0], app.assets());
//   scene.add<Tilemap>(map, *tilemapFromTiled(level.get()));
//   scene.add<TilemapRenderer>(map, TilemapRenderer{.tileset = &tileset});
//
// Tiled counts rows down from the top in pixels; Teserra is +Y up in world units (ADR-0024). The map's
// bottom-left tile becomes tile (0, 0), and pixels are divided by pixelsPerUnit (16 by default). Isometric,
// staggered and hexagonal maps keep their layout as the Tilemap's grid (ADR-0041).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/tiled.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>

namespace teserra::scene {

/// The tile layers of `map` as a Tilemap, in the same order and with the same names. Tiled's column c of row
/// r becomes tile (c, height - 1 - r), with the map's height. In an infinite map, Tiled's columns left of 0
/// get negative x and its rows above 0 get y of the height and more, so tiles and objects stay together.
/// Every tile must come from the tileset at `tilesetIndex`: tile id n of the Tilemap is that tileset's tile
/// n - 1. The tile size is the map's, in pixels, divided by `pixelsPerUnit`. The grid is the map's
/// orientation, with the stagger index that moves the same tiles as Tiled's once the rows are counted up; the
/// art size is the tileset's tile size when it is not the map's, and the art offset its tile offset.
///
/// Errors: InvalidArgument (no tileset at `tilesetIndex`, `pixelsPerUnit` not positive), Unsupported (a
/// tile of another tileset: one tileset per tilemap in v1; a tile whose y would not fit in an i32; a tile of
/// a hexagonal map turned by 60 degrees), naming the layer and the Tiled tile.
[[nodiscard]] Result<Tilemap> tilemapFromTiled(const assets::TiledMap& map, usize tilesetIndex = 0,
                                               f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit);

/// `tileset` as a Tileset: its image loaded from `registry` as a texture, cut into the tileset's grid (tile
/// size, margin, spacing, tile count). A tile's properties become its TileProperties (ADR-0036): the bool
/// "solid", the string "shape" (a name of tileShapeName(): "full", "slope", "half-bottom" and the others) and
/// the bool "one_way". A tile with collision shapes from Tiled's collision editor is solid unless "solid"
/// says otherwise, and when it has no "shape" its shape is the one its collision outlines: one unrotated
/// rectangle or polygon on the outline of a whole tile, a half tile or a slope, to within half a pixel. A
/// missing image gives the texture's fallback, like any texture. Errors: InvalidData for a shape of another
/// name, Unsupported for a solid tile whose collision outlines no shape, both naming the tileset and the
/// tile; those of Tileset::grid().
[[nodiscard]] Result<Tileset> tilesetFromTiled(const assets::TiledTileset& tileset,
                                               assets::AssetRegistry& registry,
                                               f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit);

/// The box around `object` in the map's local space (the space of tilemapFromTiled()'s tiles), at z = 0: the
/// box around its rectangle (also that of an ellipse or a text) placed in the map, around the rectangle of a
/// tile object above its bottom-left corner, around the points of a polygon or polyline, or an empty box at a
/// point. In an isometric map a rectangle becomes a diamond, and a tile object stands upright on the middle
/// of its bottom edge, as Tiled draws them. Rotation is ignored.
[[nodiscard]] Aabb tiledObjectBounds(const assets::TiledMap& map, const assets::TiledObject& object,
                                     f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit) noexcept;

/// A position of `map` in Tiled's pixels with y down (an object's position, or its position plus one of its
/// points) in the map's local space, with y up. An isometric map's positions count tile heights along its
/// two diagonal axes, as Tiled's do, and land on the matching point of the grid's diamonds.
///
///   for (const Vec2 point : patrol.points) {
///       path.push_back(tiledPointInMap(map, patrol.position + point));
///   }
[[nodiscard]] Vec2 tiledPointInMap(const assets::TiledMap& map, Vec2 pixels,
                                   f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit) noexcept;

} // namespace teserra::scene
