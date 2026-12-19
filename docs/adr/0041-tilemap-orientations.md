# ADR-0041: Isometric, staggered and hexagonal tilemaps in one grid description

- **Status:** Proposed
- **Date:** 2026-12-17
- **Related:** #588 (Tiled import), #587 (tilemap authoring features), [ADR-0024 coordinates](0024-coordinate-conventions.md), [ADR-0034 scene files](0034-scene-file-format.md), [ADR-0036 tile terrains and shapes](0036-tile-terrains-and-shapes.md), [renderer.md](../architecture/renderer.md#tilemaps), [assets.md](../architecture/assets.md)

## Context

A `Tilemap` has been a grid of squares: cell (x, y) covers [x, x + 1) x [y, y + 1) times the tile size, and its art fills that box. Tiled has four orientations: orthogonal, isometric, staggered and hexagonal. The Tiled import refused every map that was not orthogonal, which is one of the gaps #588 lists for v1.0.

Three things change once cells are diamonds or hexagons:

1. **Where a cell is.** Neighboring cells overlap their boxes, and rows or columns are moved by half a tile.
2. **How art sits on a cell.** Tiled draws a tile's image with its bottom-left corner on the bottom-left of the cell's box, so a tree taller than a diamond reaches over the cells behind it, and a tileset may move all of its art by a tile offset.
3. **What draws first.** Art that reaches over other cells has to be drawn back to front. Today a chunk is one mesh drawn in one call, and chunks draw in any order.

The rest of the tilemap stack (layers, chunks, chunk meshes, the scene file, queries, the tile sweep) should not split into one path per orientation.

## Decision (proposed)

### One grid description on the tilemap

- `Tilemap` gains `TileGrid grid`: `orientation` (`Orthogonal`, `Isometric`, `Staggered`, `Hexagonal`), `staggerAxis` (`X`, `Y`), `staggerIndex` (`Odd`, `Even`) and `hexSideLength`. The default is orthogonal, so every existing map, game and scene file keeps working unchanged.
- **Every cell has a box of the map's tile size.** The orientation only places the boxes, and the cell is the rectangle, diamond or hexagon inside its box. The geometry lives in four members of `Tilemap`, and everything else asks them:
  - `tileBox(coord)`: orthogonal `coord * size`; isometric `((x + y), (y - x)) * size / 2` (x runs down to the right, y up to the right, as in Tiled); staggered and hexagonal one step per row or column (half a tile, or half of the tile plus the hexagon's side) with every other row or column moved by half a tile.
  - `tileCenter(coord)`: the box's center.
  - `tileArtBox(coord)`: `artSize` (0 means the box's size) from the box's bottom-left corner, moved by `artOffset`.
  - `tileCoordAt(local)`: the inverse. Orthogonal floors; isometric inverts the projection; staggered and hexagonal grids take a first guess and pick the best of its 3x3 neighbors, by the diamond's distance for staggered grids and by the nearest center for hexagonal ones, which is how Tiled picks.
- `TilemapQuery::worldToTile()`, `tileCenter()` and `tileBounds()` delegate to these members, so point queries (`tileAt()`, picking under the mouse) work for every orientation.
- **Rows keep +Y up (ADR-0024).** Tiled's rows count down; the import flips them as it does for orthogonal maps, and maps a staggered map's odd/even index onto the engine's rows so that the result looks the same as in Tiled whatever the map's height.

### Art alignment from Tiled

- `Tilemap::artSize` and `artOffset` hold Tiled's alignment: art drawn from the bottom-left of the cell's box, at the tileset's tile size, moved by the tileset's `tileoffset`. A map whose tileset's tiles have the map's size leaves `artSize` at 0, as before.
- The Tiled reader (`TiledMap`, `TiledTileset`) reads `orientation`, `staggeraxis`, `staggerindex`, `hexsidelength` and `tileoffset`; a hexagon side as long as the tile, or values out of range, are `InvalidData` naming the field.
- A hexagonal map's tile turned by 60 degrees (Tiled's diagonal flag on a hexagonal map) is `Unsupported` naming the layer and the tile, as the 120 degree bit already was: hexagonal tiles are only mirrored.
- Tile objects stand on their bottom center on isometric maps and on their bottom-left elsewhere, as in Tiled; other objects get the box around their projected points.

### Draw order: back to front, a chunk in parts where needed

- Inside a chunk mesh, tiles are written back to front: from the top of the map (largest box `min.y`) down, then left to right. Chunks of one layer are sorted the same way ("up" is y, or y - x for isometric maps, whose chunks are diamonds too).
- That is enough for orthogonal and isometric maps: a chunk never needs to draw between two parts of another. It is not for staggered and hexagonal grids, where a chunk's bottom row is in front of the top row of the chunk below it but behind tall art of the chunk to its right in the same rows. **A chunk then draws in parts:** for every run of chunks at the same chunk y, the extraction emits row 31 of each chunk from left to right, then row 30, and so on down to row 0. Parts that follow each other in one mesh merge into one draw.
- `renderer::TilemapChunkDrawItem` gains `firstQuad`, the first of its quads in the mesh, so one mesh can be drawn in parts. Meshes are built and cached as before; only the draw items change.

### What stays orthogonal

- **Box queries and the tile sweep.** `TilemapQuery::tileRange()` (and so `tilesOverlapping()`, `anyOverlapping()`, `overlapsSolid()`, `moveAgainstTiles()`, `pushOutOfTiles()`, `moveInTilemap()` and the tile shapes of ADR-0036) assert that the map is orthogonal. A diamond or hexagon is not an axis-aligned box, and no v1.0 game needs to slide a box along an isometric wall. Games on those grids move in their own space and ask point queries.
- The terrain tables of ADR-0036 (edges, blob) are square neighborhoods and stay orthogonal.
- `navGridFromTiles()` asserts an orthogonal map: a `NavGrid`'s cells are squares, so flow fields and path finding on a diamond or hexagonal map wait for a navigation mesh (#586).

### Scene files

- The Tilemap codec writes `orientation`, `staggerAxis`, `staggerIndex`, `hexSideLength`, `artSize` and `artOffset` only when they differ from the defaults, so existing scene files and their goldens do not change.

## Alternatives considered

| Option | Why not |
|---|---|
| **A component per orientation** (`IsoTilemap`, `HexTilemap`) | Every system that reads tilemaps (extraction, chunk meshes, queries, scene files, the debug UI) would need one path per component. The grid is data, not a type. |
| **Bake the projection into each tile at import** (store world positions) | Loses the grid: painting, `setTile()`, chunk culling and point queries all need cell coordinates. |
| **Sort every tile of every chunk of a layer each frame** | Correct for any art height, but it rebuilds or re-sorts meshes every frame and breaks the chunk mesh cache. Drawing a chunk in parts reuses the cached mesh and only adds draw items. |
| **One draw per chunk for staggered and hexagonal maps, accept wrong overlaps** | Simple, but tall art (trees, walls), the reason to use these grids, would be cut by the next chunk. |
| **Isometric and staggered only, hexagonal later** | Hexagonal maps are the same code with a side length; leaving them out would keep #588 open for little saved work. |

## Consequences

**Positive**
- Every Tiled orientation imports, and maps look as they do in Tiled, including tall art and tile offsets.
- One geometry (four members of `Tilemap`) serves rendering, culling, queries, import and the example; orthogonal maps take the same path and cost nothing more.
- Chunk meshes and their cache are unchanged; tall art on staggered and hexagonal maps costs extra draw items, not rebuilt meshes.

**Negative / costs**
- **Breaking:** `scene::chunkBounds()` takes the map (`chunkBounds(IVec2, const Tilemap&, const Mat4&)`) instead of the tile size, because a chunk's bounds now depend on the grid and the art. `RenderExtraction::chunkOrder` holds `ExtractedChunk`s (coordinate, chunk, mesh, quads drawn) instead of coordinates.
- A staggered or hexagonal layer draws up to 32 items per row of chunks on screen, instead of one per chunk. The items still share the cached meshes and their buffers.
- Box queries and the tile sweep refuse non-orthogonal maps (by assert) until a game needs them.
- Art is assumed to reach up, not sideways: art wider than its cell, at the side of a chunk, can be covered by the next chunk's cells behind it, since chunks of orthogonal and isometric maps still draw whole.
- Tiled's hexagonal 60 and 120 degree turns are refused.

**Follow-up work**
- Box queries and collision for isometric maps, if a game asks for them (a sweep in the diamond's own axes).
- Corner and edge terrains on hexagonal grids (#587), if artists ask.
- The editor (#129) shows the grid's cells when it paints.

## Revisit if

- Draw items from staggered or hexagonal layers show up in frame times (then a mesh per row band, built with the chunk).
- Games on isometric maps need the tile sweep.
- Tiled adds another orientation.
