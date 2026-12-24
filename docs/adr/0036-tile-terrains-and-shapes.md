# ADR-0036: Terrains from Tiled Wang sets, and tile shapes in the tile sweep

- **Status:** Proposed
- **Date:** 2026-12-15
- **Related:** #587 (tilemap authoring features), #588 (Tiled import), #712 (terrains), #729 (Wang sets), #750 (tile flips), #128 (2D physics), [ADR-0033 2D physics](0033-2d-physics-library.md), [ADR-0034 scene files](0034-scene-file-format.md), [renderer.md](../architecture/renderer.md), [ecs.md](../architecture/ecs.md#collision)

## Context

#587 leaves two decisions open before its remaining slices can be planned: the format of terrain rules, and how collision shapes other than a solid box meet 2D physics.

Terrains already exist in code (`Terrain::edges`, `Terrain::blob`, `paintTerrain()`, #712), and an artist's Tiled Wang set becomes a `Terrain` (`terrainFromWangSet()`, #729); corner sets are refused for now. What is missing is a decision on whether the engine also needs a terrain file of its own.

A tile's collision is one bit today: `TileProperties::solid`. Boxes move against solid tiles with `moveAgainstTiles()`, which sweeps x, then y, and never tunnels. Box2D (ADR-0033) is proposed but not in the engine, and #128 starts with a spike. Platformers need slopes and one-way platforms now, not after the physics epic.

## Decision (proposed)

### Terrain rules

- **Tiled Wang sets are the asset format of terrain rules.** The engine adds no terrain file of its own. A game without Tiled builds a `Terrain` in code, as today.
- **Corner sets** become terrains too (a slice of #587): their tiles are chosen by the four corners of a cell, a third table next to `edges` and `blob`.
- An own terrain file waits for the editor (#129), which would write it; it would be versioned JSON in the scene file's style (ADR-0034).

### Tile shapes

- **A fixed set of shape kinds**, not free polygons. `TileProperties` keeps `solid` (whether the tile collides at all) and gains:
  - `shape` (`TileShape`): `Full` (the default, so every solid tile keeps working), `HalfBottom`, `HalfTop`, `HalfLeft`, `HalfRight`, `Slope` (rising 45 degrees from the bottom-left corner to the top-right one), `SlopeLow` and `SlopeHigh` (the two halves of a gentle slope rising one tile over two, about 26.6 degrees);
  - `oneWay` (`bool`): the tile blocks only a box that moves down onto it from above its top, so a player jumps up through it and lands on it.
- **Flips turn the shapes.** A shape is stored as drawn; the tile's flip flags (#750) mirror and turn it, so one slope tile gives all four directions and an upside-down slope is a ceiling.
- **The tile sweep reads the shapes.** `moveAgainstTiles()` and `pushOutOfTiles()` take a callback that gives a tile's collision (`TileCollision`: solid, shape and one-way) instead of a bool. A box moving along x on a slope follows its surface: its bottom stays on the slope and the y step is part of the move. `MoveResult` says when the box ends on the ground and the normal of that ground, so a game can tell a slope from a floor. Moving down onto a one-way tile stops on its top only when the box's bottom was at or above it before the move. A callback that returns only `solid` keeps today's behavior.
- **Tiled import:** a tile's string property `shape` (`full`, `half-bottom`, `half-top`, `half-left`, `half-right`, `slope`, `slope-low`, `slope-high`) and bool property `one_way`, beside the existing `solid`. An unknown shape name is `InvalidData` naming the tileset and the tile. Tiled's per-tile collision objects are not read.
- **Box2D later:** when physics arrives (#128), a chunk's shapes become Box2D static chain shapes built from the same `TileShape`s; there is no second format.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **An own terrain file now** (`*.terrain.json`) | Ready for the editor and needs no Tiled, but a table of 47 masks is hard to write by hand, and nothing would write it until the editor exists. |
| **Terrain rules in the tileset's sidecar** | Keeps rules next to the tileset, but mixes gameplay rules with import settings, which the sidecar is for. |
| **Wait for Box2D for every shape** | Free polygons from Tiled's collision editor, one collision system, but no slope or one-way platform until the physics epic and its spike are done. |
| **Free polygons now, a subset in the sweep and all of them in Box2D** | The most general data, but the sweep would refuse most shapes an artist draws, and it is the most work. |

## Consequences

**Positive**
- Artists paint terrains in Tiled, and nothing new has to be maintained for it.
- Platformers get slopes and one-way platforms without a physics engine, from tile properties an artist sets in Tiled.
- Flips multiply each shape, so a tileset needs few collision tiles.
- Existing maps and games keep working: `Full` is the default and a bool callback still works.

**Negative / costs**
- Terrain authoring needs Tiled until the editor has its own.
- Shapes are limited to the fixed kinds; anything else waits for Box2D.
- The sweep becomes more complex (slopes along x, one-way along y), and its no-tunnel guarantee must keep its tests at high speeds for every shape.
- When Box2D arrives there are two collision paths for tiles: the sweep and static chains. Games pick one per body.

**Follow-up work**
- Slices of #587: corner sets as terrains; `TileShape`, `oneWay` and `TileCollision` with the sweep's slopes and one-way tiles and their tests; the Tiled properties in #588's import; a platformer example with slopes.
- renderer.md (terrains), ecs.md (collision) and assets.md (Tiled properties) describe the result.
- Static chain shapes from tiles in the physics break-down (#128).

## Implementation notes (#587)

- **Corner sets.** `Terrain::corners()` is the third table: 16 tiles indexed by the corners that are the terrain, in the order of a Tiled corner set's `wangid` (top right, bottom right, bottom left, top left). The decision that a layer holds nothing but tiles stands: each tile of a corners terrain says which of its corners are the terrain (`cornersOf()`), and a corner is the terrain when any of the four cells round it says so. That makes painting a corner, or a cell's four, a change of the four cells round each corner only, and lets `retileTerrainArea()` give the ring round tiles set in bulk its edges. The tile with no corner of the color may be missing from a set, and is then the empty cell. `terrainFromWangSet()` no longer refuses corner sets.

## Revisit if

- Artists ask for shapes the fixed kinds cannot give (then Tiled's collision objects, through Box2D).
- The editor (#129) gets a terrain painter (then an own terrain file).
- Box2D is in the engine and games stop using the sweep for tiles (then the sweep's shapes can be frozen or removed).
