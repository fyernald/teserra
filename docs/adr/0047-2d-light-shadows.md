# ADR-0047: 2D light shadows as visibility polygons built on the CPU at extraction

- **Status:** Proposed
- **Date:** 2026-12-23
- **Related:** #591 (2D rendering extras: shadows, normal maps, shapes and instancing), #581 (2D performance baseline), #460 (pixel-art lights), [renderer.md](../architecture/renderer.md#2d-lighting), [ecs.md](../architecture/ecs.md#shapes)

## Context

2D lighting (#434) adds every `PointLight2D` into a light buffer as one instanced square, and multiplies the view's lit sprites by it. Light goes through walls: a torch lights the room behind the door, and a lamp in a corridor lights the cells on both sides. #591 asks for "shadows from 2D occluders for lights, soft and hard, with a cost setting", and leaves the technique open: a shadow map or a visibility polygon. Its acceptance asks that a scene with 50 shadow casters and 8 shadowed lights stays inside the budget of the laptop GPU, and that pixel-art lights still match their snapshots.

What the solution must do:

- Let a game mark what blocks light (a wall, a crate, a pillar) and which lights cast shadows, in components saved in scene files.
- Hard shadows for pixel art and a soft edge for smooth lighting, with one setting that trades quality for cost.
- Leave lights without shadows drawn exactly as today, one instance each, so a scene of a hundred small lights does not pay for shadows it does not use.
- Work on both backends (OpenGL now, Vulkan later) without features the RHI does not have.
- Be testable without a GPU, as most of the engine is.

## Decision (proposed)

### Occluders are outlines

A **`scene::LightOccluder2D { points, closed }`** component is an outline in its entity's space, transformed by the entity's world transform like a `PolygonRenderer`'s: a closed polygon (a crate, a pillar) or an open line (a wall, a fence). Every edge blocks light from both sides. It is saved in scene files.

A **`PointLight2D`** gets `shadows` (off by default) and `shadowSoftness`, the radius in world units of the light's source: 0 gives a hard edge, a larger source a wider penumbra. **`AmbientLight::shadowSamples`** (1 to 8, default 4) is the cost setting: how many points of a soft light's source are traced.

### Visibility polygons, built at extraction

For each shadowed light the render extraction builds the **visibility polygon** of the light's square: the part of the square that a ray from the light reaches without crossing an occluder edge. The edges are those of every occluder that reaches the light's square, gathered once a frame in world space and culled per light. Rays go to each edge end (and a hair to each side of it) and to the corners of the square; the nearest hit along each ray, sorted by angle, gives a fan of triangles. The pure function `scene::lightVisibility(origin, radius, edges, triangles)` does the geometry and is unit tested.

A soft light is traced from `shadowSamples` points spread over a disk of `shadowSoftness` around its center, each with its share of the color: where all of them see a point it gets the full light, where some do it gets a part, which is the penumbra. A hard light, or a light with one sample, is traced once from its center. Every sample keeps the light's own center and radius for the falloff, so a soft light fades as before.

### The renderer draws the polygons as it draws the squares

The frame packet gets **`shadowedLights`** (a light, its first vertex and vertex count) and **`lightAreaVertices`** (the triangles, in world units). `Lighting2D` uploads them with the frame's lights and draws each shadowed light as its triangles through a second vertex shader, `light2d_area.vert` (and `light2d_pixel_area.vert` for pixel art), which reads a world position per vertex and the light as its instance (`firstInstance`). The fragment shaders, the blending into the buffer and the apply are unchanged. Unshadowed lights stay one instanced draw.

### Pixel art

The polygon is in world units and the pixel-art buffer rasterizes it at one texel per art pixel, so a pixel-art shadow is hard and its edge is in squares, like the light. Lights without shadows draw exactly as before, so the pixel-art snapshots stay as they are.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| A 1D shadow map per light (occluders drawn into a texture, a polar pass per light, a lookup in the light shader) | Shadows from any drawn shape, sprites' alpha included, and soft edges from filtering. It needs an occluder pass, a shadow atlas and two new passes per frame on the GPU, has the shadow map's resolution artifacts at a light's edge (a thin wall can vanish far from the light), and cannot be tested without a GPU. Worth it when shadows must come from sprites' pictures; see Revisit if. |
| Shadow volumes into the stencil buffer (extrude each edge away from the light, draw the light where the stencil is clear) | The geometry is as simple, but every shadowed light needs a stencil clear, a stencil pass and a lit pass, the light buffer needs a depth-stencil attachment, and soft shadows need penumbra wedges. Visibility polygons give the same hard shadow with one draw and no stencil. |
| Ray marching a distance field of the occluders in the light shader | Soft shadows of good quality, but a distance field to build and update each frame, and a cost per fragment that grows with the light's size. Too much for the laptop budget with eight lights. |
| Visibility polygons on the GPU (compute) | The CPU cost for 50 casters and 8 lights is small (see Consequences), and the CPU path is the one that can be tested and that both backends run. A compute path can follow if the baseline says so, as GPU particles did (ADR-0043). |
| Shadows from `Collider` shapes instead of a component of their own | A wall that blocks light is often not a body, and a body (a trigger, a coin) often blocks no light. A game can copy a collider's outline into an occluder in code. |

## Consequences

**Positive**
- Exact hard shadows, a soft penumbra from the same code, and one setting for its cost.
- No new RHI features, passes or textures; two small vertex shaders and one draw per shadowed light and sample.
- The geometry is a pure function, tested on the CPU with the rest of the extraction.
- Lights without shadows, and every existing scene, draw exactly as before.

**Negative / costs**
- CPU time at extraction: for each shadowed light and sample, rays to every edge end of the occluders in reach, each tested against those edges. 50 boxes (200 edges) and 8 lights at 4 samples, with the edges culled to each light, stay well under a millisecond; a light reaching hundreds of edges costs more, which the docs say, and `shadowSamples` lowers.
- Shadows come from outlines, not from sprites' pictures: a tree casts the shadow of the outline a designer gave it.
- An occluder is in its own shadow beyond its near edges, so the sprite of a crate is dark on the side away from the light. That is what a top-down wall should do; a game that wants the caster lit draws it emissive or puts its occluder a little inside it.
- Memory per frame for the triangles: a few hundred vertices per light and sample, in the packet's reused vectors.

**Follow-up work**
- `LightOccluder2D`, `PointLight2D::shadows` and `shadowSoftness`, `AmbientLight::shadowSamples`, `lightVisibility()`, the extraction and the renderer's area draws, with tests and docs (#591 sub-issue).
- Occluders from tilemap layers (a layer's solid tiles as outlines), so a dungeon's walls cast shadows without an occluder per tile.
- A light's shadow in the debug UI's Renderer window: the edges in reach and the polygon.
- Normal-mapped sprites (#591's next part) use the same light buffer; shadows apply to them unchanged.

## Revisit if

- Games need shadows from the pictures of sprites (foliage, characters), which outlines cannot give: then a shadow map per light.
- The 2D baseline (#581) shows the extraction's shadow time over its budget with the scenes games make: then a sweep with sorted events, or the compute path.
