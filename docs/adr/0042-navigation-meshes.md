# ADR-0042: Navigation meshes of convex polygons, with the agent's radius applied when the mesh is built

- **Status:** Proposed
- **Date:** 2026-12-17
- **Related:** #586 (navigation), #634 (grid path finding), [ecs.md](../architecture/ecs.md#navigation-meshes), [ADR-0008 math aliases](0008-glm-math-behind-aliases.md)

## Context

#586 asks for path finding on a grid and on navigation meshes. The grid side is in: `PathFinder` searches a `NavGrid` cell by cell, `PathQueue` runs many searches on the job system, and `PathFollower` walks a way. What is missing is the mesh: a level drawn as shapes, not tiles, has no grid, and on a large grid a search that visits every cell between two far points is slow (a corner-to-corner search on a 128 × 128 grid takes about 0.3 ms).

What the solution must do:

- Represent the walkable floor so that a search visits a few areas instead of many cells, and returns a way with a waypoint only where the agent turns.
- Build that floor from what a game already has: a `NavGrid` (a tilemap's walls) and polygons (a level drawn in a tool).
- Keep an agent with a size off the walls, at corners too, without the follower sliding along a wall.
- Search without allocating once warmed up, like `PathFinder`, and let many threads read one mesh.

## Decision (proposed)

### The mesh

- **Convex polygons joined by portals.** A `NavMesh` holds counterclockwise convex polygons in flat arrays (corners, polygons, portals). A portal is the stretch of edge two polygons share, with its ends as seen from inside. Inside a convex polygon any straight line is walkable, so a search only has to choose which polygons to cross.
- **From a grid:** the free floor is covered greedily with rectangles (a row as far as it is free, then up while the rows above are free over the same span). Rectangles that share part of an edge are joined by a portal; a corner alone does not join them, so no way cuts between two blocked cells that meet at a corner, as on the grid.
- **From polygons:** an outline and holes are joined into one ring by bridges from each hole to the outline, cut into triangles by ear clipping, and the triangles are merged where the result stays convex (Hertel and Mehlhorn). These are short, well-known steps with no dependency; the result has at most four times as many polygons as the best convex split, which is fine for a search.
- **A bucket grid** over the mesh's box lists the polygons whose boxes overlap each bucket, so finding the polygon under a point looks at a few polygons.

### The search

- **A\* over the polygons.** The cost of a step into a neighbor is the distance from where the way entered the polygon to the point where a straight line toward the goal crosses the portal (clamped to the portal). Portal middles were tried first and gave ways up to 1.39 times the shortest on random grids; the crossing points bring the worst to about 1.2 times, and the funnel makes the chosen corridor's way as short as it can be.
- **The funnel algorithm** (the "simple stupid funnel") pulls the way through the corridor's portals tight, keeping a waypoint only at a corner it turns at.
- **Memory** is kept in the `NavMeshPathFinder` with a stamp per search, as in `PathFinder`: searches on meshes of as many polygons allocate nothing.

### The agent's radius belongs to the mesh

`NavMeshBuild::agentRadius` grows the walls when the mesh is built, so the mesh holds the places an agent's center can be and any way on it keeps that far from the walls. A game with agents of several sizes builds a mesh for each size; a search takes no radius.

- **On a grid**, the floor is cut at every cell edge and a radius either side of it, and a piece is a wall when it lies within the radius of a blocked cell or the border. The walls grow as squares, so a way keeps the radius from a wall's side and a little more from its corner, and the rectangles stay rectangles.
- **On polygons**, every wall moves in by the radius: a corner where the floor turns in moves to where the two moved walls meet (a mitre), and a corner where the floor wraps around a wall sharper than a right angle gets two corners a radius past it, so no point of the floor is nearer to the wall than the radius. When the grown walls cross or meet, the radius closes the shape and the build fails with an error that says so.

## Alternatives considered

- **Narrowing the portals at search time** (a radius per search on one mesh). Tried first: shrinking each portal by the radius at the ends that touch a wall keeps the way off the corners but not off the walls between them, so a way could run along a wall's face. Giving each corner a clearance from the walls around it and chaining the portals' ends fixed some cases but made flat, zero-width portals where several rectangles meet on a straight side, and the funnel then zigzagged. A property test of 200 random grids found ways nearer to a wall than the radius every time. Building the radius in, as Recast and Godot do, makes the property hold by construction and keeps the search simple. The cost is one mesh per agent size, which games with a few sizes of agent accept.
- **Triangle meshes only** (constrained Delaunay). Gives the best-shaped triangles, but needs a robust triangulation library or a much longer one of our own, and more polygons for the search than merged convex polygons. Ear clipping and merging are enough for level geometry drawn by hand.
- **Recast as a dependency.** It voxelizes 3D geometry, which a 2D engine does not have, and brings far more than the engine needs. The decisions here keep the format compatible in spirit (convex polygons, portals, per-size meshes) if a 3D navigation library is chosen later.
- **Waypoint graphs.** Cheap, but ways follow the graph's edges and need smoothing against the walls again; a mesh gives the walkable area itself.

## Consequences

- A level drawn as shapes gets path finding, and a large open map gets searches that visit a few polygons: on a 128 × 128 grid with scattered obstacles a corner-to-corner search on the mesh takes about 13 µs against about 0.3 ms on the grid (benchmarks/README.md).
- Agents of several sizes need a mesh each, and a change of the walls needs a rebuild (about 3.4 ms for that 128 × 128 grid). Changing walls at runtime stays the grid's job; rebuilding a mesh on the job system, or by tiles, can come later without changing the search.
- The extra costs of a grid's cells are not kept in the mesh: priced terrain stays on the grid and flow fields.
- `PathQueue` and `PathFollower` still search grids. Running mesh searches through them is a follow-up that needs no change to the mesh.
