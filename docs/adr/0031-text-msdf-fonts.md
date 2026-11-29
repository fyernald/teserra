# ADR-0031: Text with MSDF glyph atlases, generated at build time

- **Status:** Accepted
- **Date:** 2026-11-29
- **Related:** #137 (spike), #377 (iteration 22), #256 (showcase game), [renderer](../architecture/renderer.md), [ADR-0017 shader pipeline](0017-shader-pipeline.md), [ADR-0024 conventions](0024-coordinate-conventions.md)

## Context

Games need text: HUDs, menus, damage numbers, world-space labels. The debug UI has Dear ImGui's own font, which is for debugging only, and the demo game draws a hand-made pixel font. Text must stay sharp under camera zoom and UI scaling, which a 2D game uses all the time, and later in 3D. The spike (#137) compared stb_truetype bitmaps with msdfgen multi-channel signed distance field (MSDF) atlases on the same font: the numbers and images are on #137.

## Decision

- **Vector fonts (TTF/OTF) become MSDF glyph atlases:** msdfgen's core, fed the glyph outlines from stb_truetype (no FreeType), at 32 px per em with a 4-pixel distance range, in an `Rgba8Unorm` atlas (data, never sRGB) with a one-texel gutter between glyphs. Metrics are in ems: ascender, descender, line gap, each glyph's advance and quad, kerning pairs.
- **Generated at build time** by a tool, `teserra_fontc`, like shaders (ADR-0017): `teserra_add_fonts()` turns a font (and an optional import sidecar with its character set; default printable ASCII and Latin-1) into a `.tfont` file or embeds it. msdfgen is a dependency of the tool only; games do not link it. The engine embeds one OFL-licensed font as its default.
- **Bitmap fonts from images** (BMFont text format and its page image) are the second path, for pixel-art fonts, drawn with nearest sampling. They load into the same font data and use the same layout and renderer.
- **Layout:** left to right, UTF-8 in, with kerning, line breaks, word wrap at a width and left / center / right alignment, in ems, scaled by the text's size. No shaping (ligatures, complex scripts, bidirectional text): HarfBuzz is a later decision.
- **Rendering:** glyph quads batched like sprites, with the standard median + `fwidth` screen-range shader; color and an outline per text. Sizes are pixels (or world units) per em everywhere.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| Bitmaps baked at run time with stb_truetype, one bake per size | Best at 10–14 px and the least code, but memory grows with size² for every size used (the 160 px ASCII bake alone fills most of a 2048² atlas), and any zoom blurs or needs a rebake. |
| One bitmap bake, scaled | Drops strokes below its size and blurs above it. |
| MSDF generated at run time | The same quality, but games would link msdfgen and pay about 1 s per 95 glyphs at start (Debug). |
| Single-channel SDF | Simpler, but rounds sharp corners at large sizes; MSDF costs the same to make. |
| FreeType | Better hinting for tiny UI text, but a large dependency with FTL/GPL licensing. |

## Consequences

**Positive**
- One atlas per font is sharp at every size, zoom and rotation; outlines and shadows come from the distance in the shader, without extra atlases.
- Games link no font library; the atlas and metrics are loaded like any asset.

**Negative / costs**
- A new tool and a new vcpkg dependency (`msdfgen`, MIT, core only) for it.
- Text at 10 px is slightly softer than a size-matched bitmap; bitmap fonts remain for pixel-exact UI text.
- The shader needs derivatives (`fwidth`), which OpenGL and Vulkan fragment shaders have.

**Follow-up work**
- #379 font data and layout, #380 the tool and the default font, #381 the Text component and text pass, #382 bitmap fonts.

## Revisit if

- Games need large character sets (CJK): glyphs generated on demand at run time, or several atlas pages.
- Small text on low-DPI screens is a complaint: size-matched bitmaps or hinting for those sizes.
- Complex scripts are needed: shaping with HarfBuzz.

## Spike notes to carry into the implementation

1. stb_truetype's `font_size` is the ascent-to-descent height, not the em: use `stbtt_ScaleForMappingEmToPixels` (pixels per em).
2. MSDF glyphs need a gutter, or linear filtering pulls in the neighbour's distances.
3. msdfgen bitmaps are bottom-up (y up, like TrueType); the atlas is top-down (ADR-0024): flip rows on copy.
4. TrueType contours need `normalize()` and `orientContours()` before edge coloring.
5. Dark text on a light background looks thinner with linear blending into an sRGB target than white on dark.
