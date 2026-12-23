#pragma once

// Aseprite files (docs/architecture/assets.md#aseprite-files, #607): the `.aseprite` and `.ase` files the
// artist saves, read without an export. Each frame is the image of its visible layers composed, with its
// duration; tags and slices come along. The renderer turns a file into a sprite sheet
// (renderer::AsepriteLoader).
//
//   Result<AsepriteFile> hero = readAseprite(bytes);
//   hero->frames[2].image                  // RGBA8, the canvas size
//   hero->tags[0].name                     // "walk", frames tags[0].from to tags[0].to

#include <teserra/assets/image.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace teserra::assets {

/// One frame of an Aseprite file: its visible layers composed into the canvas.
struct AsepriteFrame {
    /// RGBA8 of the canvas size, straight alpha.
    ImageData image;
    /// How long the frame shows, in milliseconds.
    u32 durationMs = 100;
};

/// The direction a tag plays its frames in.
enum class AsepriteDirection : u8 {
    Forward,         ///< from `from` to `to`
    Reverse,         ///< from `to` to `from`
    PingPong,        ///< forward, then back
    PingPongReverse, ///< backward, then forward again
};

/// A frame tag: a named run of frames, an animation.
struct AsepriteTag {
    /// The tag's name.
    std::string name{};
    /// The first frame index.
    u32 from = 0;
    /// The last frame index, `from` or after it.
    u32 to = 0;
    /// The order the frames play in.
    AsepriteDirection direction = AsepriteDirection::Forward;
    /// How many times the tag plays; 0 repeats it forever.
    u32 repeat = 0;
};

/// A slice: a named rectangle of the canvas, as it is from its first key on (Aseprite slices can move from
/// frame to frame; the first key is the one read).
struct AsepriteSlice {
    /// The slice's name.
    std::string name{};
    /// The frame from which the key is.
    u32 frame = 0;
    /// The rectangle's top-left pixel, top-left origin. It may stick out of the canvas.
    IVec2 position{0};
    /// Width and height in pixels.
    UVec2 size{0U};
    /// Nine-slice borders in pixels (left, top, right, bottom) of a slice with a center; all zero without.
    std::array<u32, 4> border{};
    /// The pivot, in pixels from the rectangle's top-left corner, when the slice has one.
    std::optional<IVec2> pivot{};
};

/// What readAseprite() takes from a file.
struct AsepriteFile {
    /// The canvas's width and height in pixels.
    UVec2 size{0U};
    /// Every frame, in order.
    std::vector<AsepriteFrame> frames{};
    /// The frame tags, in the file's order.
    std::vector<AsepriteTag> tags{};
    /// The slices, in the file's order.
    std::vector<AsepriteSlice> slices{};
};

/// Reads an Aseprite file (`.aseprite`, `.ase`) in RGBA, grayscale or indexed color. Each frame composes the
/// visible image layers, bottom to top, with the cels' and the layers' opacity and each cel's z-index; a
/// layer in a hidden group is hidden. Every blend mode is drawn as "normal" for now, and tilemap layers are
/// left out, as are the slices' later keys.
///
/// Errors: InvalidData (not an Aseprite file, a size field or chunk that runs past the data, a cel that is
/// not inside its frame's data or does not decompress), Unsupported (a color depth other than 32, 16 or 8
/// bits, or a canvas larger than `limits` allows).
[[nodiscard]] Result<AsepriteFile> readAseprite(std::span<const std::byte> bytes,
                                                const ImageDecodeConfig& limits = {});

} // namespace teserra::assets
