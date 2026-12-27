# ADR-0052: Tileset files, and tilesets that hold their terrains

- **Status:** Proposed
- **Date:** 2026-12-27
- **Related:** #1033 (tilemap tools of the editor), #129 (editor), [ADR-0036 tile terrains and shapes](0036-tile-terrains-and-shapes.md), [ADR-0039 own file extensions](0039-own-file-extensions.md), [ADR-0050 editor documents](0050-editor-documents-and-undo.md), [renderer.md](../architecture/renderer.md#tileset-files), [editor.md](../architecture/editor.md#tiles)

## Context

A `TilemapRenderer` names its `Tileset` by path, but no file format loads one. A tileset is made in code (`Tileset::grid()` with a texture and a list of `TileProperties`) or converted from a Tiled tileset (`tilesetFromTiled()`), and its terrains (ADR-0036) are separate values the game keeps beside it (`Terrain::edges()`, `terrainFromWangSet()`). A scene that saved a tilemap could therefore only point at a tileset that game code had made under that path first.

The editor's tilemap tools (#1033) need three things from a tileset that this leaves out:

- **To open one by its file**, so a tilemap in a saved scene draws with its tileset in the editor and in the game without code.
- **Its terrains with it**, so the brush can offer them and the tile edits can keep their edges (`TileTarget::terrains`), whichever map uses the tileset.
- **A file the editor writes**, for the tileset editor: the cell size, each tile's collision (solid, shape, one way) and which sides of a terrain each tile is drawn for.

## Decision (proposed)

### A `.ttileset` file, read as a `Tileset` asset

A tileset file is JSON with its own extension, as ADR-0039 asks of every format the engine defines. It names a texture relative to the file, cuts it with the grid keys of a sprite sheet file (`cellSize`, `margin`, `spacing`), lists the tiles whose properties are not the defaults by id, and lists the terrains by name, kind and table of tile ids:

```json
{"version": 1, "texture": "terrain.png", "grid": {"cellSize": [16, 16]},
 "tiles": [{"id": 5, "solid": true, "shape": "slope"}],
 "terrains": [{"name": "Grass", "kind": "edges", "tiles": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]}]}
```

`scene::TilesetLoader`, registered with the scene module's loaders, loads it as an `Asset<Tileset>`, with the texture as a dependency for loads in the background, and reloads it in place when the file changes. `parseTilesetDef()` and `writeTilesetDef()` read and write the file as a `TilesetDef`, so the editor changes a value and writes the file back without touching anything else in it. Shapes keep the names Tiled properties already use (`tileShapeName()`).

### A tileset holds its terrains

`Tileset::terrains()` and `terrainName()` hold the terrains painted with its tiles, set with `setTerrains()`. A tileset file fills them; one made in code has none until it is given them. A terrain is still the value of ADR-0036, chosen by its neighbors; it only lives with its tiles now, as a Wang set lives in a Tiled tileset. The brush, the tile edits and generation take them from the map's tileset.

### Slots of a terrain's table, for tools

A terrain's table has one tile for each combination of the neighbors (or corners) it is chosen by. `terrainSlot()` gives the place in the table of a mask of neighbors, `terrainSlotMask()` the mask of a place, and `makeTerrain()` makes a terrain of any kind from its table. A tool marks the sides a tile is drawn for (as Godot's terrain peering bits do) and writes the tile into that slot (`TerrainDef::assign()`), without the person knowing the table's order.

## Consequences

- A scene can save a tilemap with its tileset by path and open it anywhere; the tileset editor is a view of one file, so changes need no scene edit and are not in the scene's undo history. The file on disk is the record, as with any other asset the editor writes.
- Tilesets made in code and those from Tiled keep working unchanged; `tilesetFromTiled()` can fill terrains from Wang sets later.
- `tileset.hpp` now includes `terrain.hpp`, whose `neighbor` namespace is visible wherever a tileset is.
- The format is versioned (`kTilesetFileVersion`); a later version (more properties, or per-tile custom properties with #90) gets a new version number and a reader for the old one.

## Alternatives considered

| Option | Why not |
|---|---|
| **Keep terrains outside the tileset, in their own file** | Every map would name two files that only work together, and a brush would have to find which terrain file belongs to the map's tileset. |
| **Tiled's `.tsj` as the editor's own format** | It is Tiled's format, not ours to extend (ADR-0039); its Wang sets are colors on corners and edges, so a blob terrain would not round trip, and writing it back would drop what the editor does not know. Reading `.tsj` stays as it is. |
| **Tileset settings in the texture's import sidecar (`.tmeta`)** | A sidecar describes how one file is imported, and one texture can be cut into tilesets in more than one way. |
