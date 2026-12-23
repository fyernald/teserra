# ADR-0048: Normal-mapped sprites through a normal buffer that the lights read

- **Status:** Proposed
- **Date:** 2026-12-23
- **Related:** #591 (2D rendering extras: shadows, normal maps, shapes and instancing), #434 (2D lighting), #460 (pixel-art lights), [ADR-0047 light shadows](0047-2d-light-shadows.md), [renderer.md](../architecture/renderer.md#2d-lighting)

## Context

2D lighting adds every light into a light buffer and multiplies the view's lit sprites by it. The buffer knows how much light reaches a point, not from where, so a lit stone wall looks as flat as an unlit one. #591 asks for "normal-mapped sprites lit by the 2D lights": a sprite with a second picture whose colors are the directions its surface faces, so that a torch on the left lights the left edges of the bricks.

What the solution must do:

- Let a sprite name a normal map beside its texture, in a component saved in scene files.
- Light a normal-mapped sprite by the direction to each light, with shadows (ADR-0047) and pixel-art lights (#460) working as they do.
- Leave every sprite without a normal map, and every frame without one, drawn exactly as today.
- Turn with the sprite: a rotated or flipped sprite must not keep its light from the old side.
- Need no feature the RHI lacks, and no change to the sprite vertex that custom materials and tilemap chunks share.

## Decision (proposed)

### A sprite names its normal map

`SpriteRenderer::normalMap` (an `Asset<Texture>`, saved in scene files) and `renderer::SpriteDrawItem::normalMap` name the picture, laid out like the texture (the same frame of an atlas at the same UVs) in the usual convention: red to the right, green up, blue toward the viewer, `(0.5, 0.5, 1)` facing the camera. A `PointLight2D` gets a `height` above the sprites' plane in world units, which sets how steeply its light falls: low lights rake across the surface, high ones light it more evenly.

### A normal buffer per lit view

When a lit frame has a lit sprite with a normal map, the sprite pass draws a **normal buffer** for each view that has a light buffer, before the lights: the same size and the same camera as the light buffer (the view's at `bufferScale`, or the pixel-art grid's). Every lit sprite draws into it in its draw order, so a sprite in front hides what is behind it: a sprite with a normal map writes its normal and a mark, a sprite without one writes no mark. A texel is covered where the sprite's texture alpha is at least one half; the buffer keeps the topmost sprite there.

The normal is turned from the sprite's picture into the world in the fragment shader, from the screen derivatives of the world position and the UV (a tangent frame per pixel), so rotation, mirroring, atlases and the sprite's own UV rectangle need no data in the vertex.

### The lights read it

The light shaders (`light2d.frag`, `light2d_pixel.frag`, through their square and area vertex shaders) read the normal buffer's texel under the fragment. Where it carries a mark, the light is scaled by the cosine between the normal and the direction to the light at its height; where it does not, the light adds exactly as today. Without a normal-mapped sprite in the frame, the light pipelines read a one-texel buffer without a mark, and no normal pass runs.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| Lighting in the sprite shader: each sprite loops over the lights that reach it | The standard forward approach, and exact per sprite, but it needs a light list per draw (a storage buffer and a binning pass), every lit sprite then pays for every light near it, and the light buffer, shadows and pixel-art lights would have to be built a second way. The buffer keeps one lighting path. |
| A full G-buffer (color, normal, depth) and a deferred resolve | Moves every lit draw into a second target and a resolve pass for one more channel of information. The normal buffer adds one pass for the sprites that need it and leaves the color path alone. |
| A tangent per vertex | Exact for all sprites, but it grows the `SpriteVertex` that custom materials, tilemap chunks and meshes share. Screen derivatives give the same frame for the quads and meshes of a sprite pass. |
| Blending normals by the sprite's alpha | Normals do not blend into a meaningful direction, and the mark would be blended with them. A half-alpha cut keeps both exact; at the light buffer's half resolution the edge is not visible. |

## Consequences

**Positive**
- Normal-mapped sprites light from the side their lights are on, with shadows and pixel art.
- Frames without normal maps do no extra work and draw exactly as before.
- No change to the sprite vertex, the batching of sprites without normal maps, or custom materials.

**Negative / costs**
- One more render pass per lit view and a second bind of the lit sprites when a frame uses normal maps; batches split where two sprites with the same texture have different normal maps.
- The normal buffer has the light buffer's resolution, so at `bufferScale` 0.5 a normal map's detail is lit at half the view's resolution; a game wanting full detail raises `bufferScale`.
- Tilemap chunks, meshes, texts and particles write no normals: a normal-mapped sprite seen through them lights as itself. Tile normal maps are follow-up work.
- The half-alpha cut gives normal-mapped sprites a hard edge in the light, not in their color.

**Follow-up work**
- `SpriteRenderer::normalMap`, `SpriteDrawItem::normalMap`, `PointLight2D::height`, the normal pass and the light shaders, with tests and docs (#591 sub-issue).
- Normal maps for tilesets, sprite sheets and Aseprite layers (#607), so an atlas and its normal atlas load together.
- A view of the normal buffer in the debug UI's Renderer window, next to the light buffer's.

## Revisit if

- Games want specular highlights or other material terms, which a normal and a mark do not carry: then a small G-buffer.
- The sprite pass moves to a GPU-driven path (#591's other open decision), which would make a light list per tile cheap and lighting in the sprite shader attractive.
