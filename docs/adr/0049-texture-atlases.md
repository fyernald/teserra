# ADR-0049: Texture atlases packed by the engine when an atlas file loads

- **Status:** Proposed
- **Date:** 2026-12-23
- **Related:** #607 (asset pipeline, atlases, import settings and Aseprite files), #585 (packaging), #138 (2D performance baseline), [ADR-0024 coordinates](0024-coordinate-conventions.md), [ADR-0039 own file extensions](0039-own-file-extensions.md), [assets.md](../architecture/assets.md#texture-atlases)

## Context

A sprite batch breaks at every new texture (`SpriteBatcher`, the texture groups of the sprite pass). A game whose sprites, icons and UI pieces are each their own PNG draws one batch per image, and #607's acceptance asks that 200 different small sprites draw in fewer than 5 batches. Sprite sheets (`SpriteSheet`) solve this when the artist has already put everything in one image, but artists save one file per icon or per animation, and putting them together by hand is the kind of step that stops being done.

#607 lists the open decision: where the atlas build runs, as a CMake step or in the editor. The editor does not exist yet (#129), and nothing in the engine bakes assets at build time: v1 loads source formats directly (assets.md, "Importing vs runtime formats"), and the cooker is future work.

What the solution must do:

- Pack many images into one texture with padding and extruded edges, so filtering and mips of one image never sample its neighbors, without rotation, which pixel art does not survive.
- Keep the way sprites find their art: by name, as with sprite sheets (`find("coin")`, `regionsNamed(sheet, "walk")`), so a game moves to an atlas by changing one path.
- Work today, in a running game and with hot reload, and later from a build step or the editor without a second implementation.

## Decision (proposed)

### The packer is a function of the assets module

`assets::layoutAtlas(sizes, settings)` places rectangles in the smallest power-of-two atlas up to `maxSize` (MaxRects, best short side fit, largest first, no rotation), and `assets::packAtlas(images, settings)` copies the images into it with `padding` transparent texels between them and their edges repeated `extrude` texels outward. Both are plain CPU code on `ImageData`, with no GPU or file system, so a build step, a packaging tool (#585) or the editor can call them as they are. The same input always gives the same layout.

### An atlas is a sprite sheet loaded from a `.tatlas` file

A `.tatlas` file (JSON, ADR-0039) lists the images, the packing settings and `pixelsPerUnit`. `renderer::AtlasLoader`, registered with the renderer's loaders, loads it as an `Asset<SpriteSheet>`: it reads and decodes the images, packs them and makes one texture, and each image becomes a region named after its file, or its `"name"`, or is cut by a `"grid"` into cells named `<namePrefix><index>` (the image's name by default). Every cell is packed on its own, with its own padding and edge, so frames of an animation do not bleed into each other.

```json
{"images": ["coin.png", "gem.png", {"path": "hero_walk.png", "grid": {"cellSize": [16, 16]}}],
 "padding": 1, "extrude": 0, "maxSize": 4096, "pixelsPerUnit": 16}
```

Because the result is a `SpriteSheet`, every user of sheets takes an atlas without change: `spriteFromSheet()`, animation clips, UI nine-slices, `regionsNamed()`. The atlas's own `.tmeta` import settings choose sRGB or linear and mipmaps, as a PNG's do.

### Packing runs at load time for now

The atlas is packed when the file loads, in the game and in tests. A reload of the `.tatlas` file packs it again and replaces the sheet in place; the texture is named after its content, so sprites made before keep the old texture until they are made again, and a reload that packs the same texels shares it. A change to one of the images is seen when the atlas file is next reloaded or the game restarts: the registry watches the files an asset is loaded from, not the files a loader reads.

## Consequences

- Fewer batches for games made of many small images, with no change to how sprites name their art.
- Loading an atlas decodes every image and packs them each time the game starts. For the sizes of a 2D game (hundreds of small images) this is milliseconds; a game with very large atlases can bake them once the cooker exists.
- The packer has one implementation for the run-time loader and the future build step and editor tool.

## Alternatives considered

- **A CMake step that writes the atlas PNG and a `.tsheet`.** It costs nothing at run time and is how the cooker will work, but it needs a host tool built before the game, does not reload while the game runs, and leaves two generated files beside the sources. The packer being a library function keeps this open: such a step calls `packAtlas()` and writes what the loader would have made.
- **Packing in the editor.** The editor does not exist yet (#129); it will call the same functions.
- **A texture array instead of an atlas.** Layers of one size suit tiles, not images of mixed sizes, and would need another sprite shader path.
- **Rotating images to pack tighter.** Pixel art turned by a quarter turn needs its UVs turned in every shader that samples it; the gain is a few percent of fill.

## Implementation notes

- `assets::AtlasSettings`, `AtlasLayout`, `PackedAtlas`, `layoutAtlas()` and `packAtlas()` in `<teserra/assets/atlas.hpp>`; `assets::cropImage()` in `<teserra/assets/image.hpp>`.
- `renderer::AtlasLoader` and `renderer::gridRegions()` (the cells `SpriteSheet::grid()` cuts, shared with the atlas) in `<teserra/renderer/sprite_sheet.hpp>`; `Texture::fromImage()` makes a texture of an image with import settings, shared with `TextureLoader`.
- Aseprite files (`renderer::AsepriteLoader`) pack their frames and slices with the same code.
- Not yet: trimming transparent edges, several atlas pages when the images do not fit in one, Aseprite files as atlas entries, and reloading an atlas when one of its images changes.
