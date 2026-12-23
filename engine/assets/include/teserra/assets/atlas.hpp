#pragma once

// Texture atlases (ADR-0049, docs/architecture/assets.md#texture-atlases): many small images packed into one,
// so sprites cut from them share a texture and draw in fewer batches.
//
//   std::vector<ImageData> icons = ...;                       // decoded PNGs
//   Result<PackedAtlas> atlas = packAtlas(icons, {.padding = 1, .extrude = 1});
//   atlas->placements[3]                                      // where icons[3] went, in texels

#include <teserra/assets/image.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <span>
#include <vector>

namespace teserra::assets {

/// How packAtlas() and layoutAtlas() lay the images out.
struct AtlasSettings {
    /// Transparent texels between neighboring images (after their extruded edges), so linear filtering and
    /// mips of one image do not sample its neighbors.
    u32 padding = 1;
    /// Texels each image's edge is repeated outward by, so a sprite drawn at a fraction of a texel shows its
    /// own edge, not the padding. 0 for pixel art drawn at whole texels.
    u32 extrude = 0;
    /// The largest width and height of the atlas in texels. Atlases are powers of two up to it, the smallest
    /// that holds every image.
    u32 maxSize = 4096;
};

/// The size of an atlas and the top-left texel of each image in it, in the order the sizes were given.
struct AtlasLayout {
    /// Width and height in texels, powers of two.
    UVec2 size{0U};
    /// Where each image's own texels start (inside its extruded edge), top-left origin.
    std::vector<UVec2> positions;
};

/// Places rectangles of `sizes` texels in the smallest power-of-two atlas up to settings.maxSize that holds
/// them all, without rotating any (pixel art keeps its orientation), largest first, each where it leaves the
/// least space beside it (MaxRects, best short side fit). The same sizes and settings give the same layout.
///
/// Errors: InvalidArgument (no sizes, an empty size, or a zero maxSize), Unsupported (the images do not fit
/// in maxSize x maxSize; the message gives their count and maxSize).
[[nodiscard]] Result<AtlasLayout> layoutAtlas(std::span<const UVec2> sizes, const AtlasSettings& settings);

/// An atlas image and where each source image went in it.
struct PackedAtlas {
    /// The atlas: transparent except for the images and their extruded edges.
    ImageData image;
    /// The top-left texel of each source image, in the order given; its size is the image's.
    std::vector<UVec2> positions;
};

/// Packs `images` into one image laid out by layoutAtlas(), each copied with its edges extruded by
/// settings.extrude.
///
/// Errors: those of layoutAtlas(), and InvalidArgument for an image whose pixels do not match its size.
[[nodiscard]] Result<PackedAtlas> packAtlas(std::span<const ImageData> images, const AtlasSettings& settings);

} // namespace teserra::assets
