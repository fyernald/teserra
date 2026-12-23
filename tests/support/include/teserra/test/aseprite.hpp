#pragma once

// Test helper: writes Aseprite files in memory (the layout of docs/ase-file-specs.md in Aseprite's
// repository), with every chunk in the first frame and cels raw or zlib-stored, so that tests choose the
// layers, cels, tags and slices exactly. #include <teserra/test/aseprite.hpp>
//
//   test::AseDocument doc{.width = 4, .height = 4};
//   doc.layers.push_back({.name = "body"});
//   doc.frames.push_back({.duration = 80, .cels = {{.layer = 0, .width = 4, .height = 4, .pixels = rgba}}});
//   const std::vector<std::byte> file = test::writeAseprite(doc);

#include <teserra/core/types.hpp>
#include <teserra/test/png.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::test {

/// A layer: an image layer, or a group of the layers after it one child level down.
struct AseLayer {
    std::string name{};
    bool visible = true;
    bool group = false;
    bool background = false;
    u16 childLevel = 0;
    u8 opacity = 255;
};

/// A cel of a frame: `pixels` in the document's depth (4, 2 or 1 bytes per pixel), or a link to the cel of
/// the same layer in `linkedFrame`.
struct AseCel {
    u16 layer = 0;
    i16 x = 0;
    i16 y = 0;
    u16 width = 0;
    u16 height = 0;
    std::vector<u8> pixels{};
    u8 opacity = 255;
    i16 zIndex = 0;
    bool compressed = false;
    std::optional<u16> linkedFrame{};
};

/// A frame and its cels.
struct AseFrame {
    u16 duration = 100;
    std::vector<AseCel> cels{};
};

/// A frame tag.
struct AseTag {
    std::string name{};
    u16 from = 0;
    u16 to = 0;
    u8 direction = 0;
    u16 repeat = 0;
};

/// A slice with one key, on frame 0.
struct AseSlice {
    std::string name{};
    i32 x = 0;
    i32 y = 0;
    u32 width = 0;
    u32 height = 0;
    std::optional<std::array<i32, 4>> center{}; // x, y, width, height
    std::optional<std::array<i32, 2>> pivot{};
};

/// What writeAseprite() writes.
struct AseDocument {
    u16 width = 1;
    u16 height = 1;
    u16 depth = 32;
    u8 transparentIndex = 0;
    std::vector<std::array<u8, 4>> palette{};
    /// The colors of an old palette chunk, written after the palette as Aseprite does; empty for none.
    std::vector<std::array<u8, 3>> oldPalette{};
    std::vector<AseLayer> layers{};
    std::vector<AseFrame> frames{};
    std::vector<AseTag> tags{};
    std::vector<AseSlice> slices{};
};

namespace detail {

inline void putWord(std::vector<u8>& out, u32 value) {
    out.push_back(static_cast<u8>(value));
    out.push_back(static_cast<u8>(value >> 8U));
}

inline void putDword(std::vector<u8>& out, u32 value) {
    putWord(out, value & 0xFFFFU);
    putWord(out, value >> 16U);
}

inline void putString(std::vector<u8>& out, std::string_view text) {
    putWord(out, static_cast<u32>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

inline void putChunk(std::vector<u8>& frame, u16 type, const std::vector<u8>& data) {
    putDword(frame, static_cast<u32>(data.size() + 6));
    putWord(frame, type);
    frame.insert(frame.end(), data.begin(), data.end());
}

} // namespace detail

/// The bytes of an Aseprite file of `doc`.
inline std::vector<std::byte> writeAseprite(const AseDocument& doc) {
    using detail::putDword;
    using detail::putString;
    using detail::putWord;
    std::vector<u8> body;
    for (usize index = 0; index < doc.frames.size(); ++index) {
        std::vector<u8> chunks;
        u32 count = 0;
        const auto chunk = [&](u16 type, const std::vector<u8>& data) {
            detail::putChunk(chunks, type, data);
            ++count;
        };
        if (index == 0) {
            if (!doc.palette.empty()) {
                std::vector<u8> data;
                putDword(data, static_cast<u32>(doc.palette.size()));
                putDword(data, 0);
                putDword(data, static_cast<u32>(doc.palette.size() - 1));
                data.insert(data.end(), 8, 0);
                for (const std::array<u8, 4>& color : doc.palette) {
                    putWord(data, 0);
                    data.insert(data.end(), color.begin(), color.end());
                }
                chunk(0x2019, data);
            }
            if (!doc.oldPalette.empty()) {
                std::vector<u8> data;
                putWord(data, 1); // one packet, from color 0
                data.push_back(0);
                data.push_back(static_cast<u8>(doc.oldPalette.size()));
                for (const std::array<u8, 3>& color : doc.oldPalette) {
                    data.insert(data.end(), color.begin(), color.end());
                }
                chunk(0x0004, data);
            }
            for (const AseLayer& layer : doc.layers) {
                std::vector<u8> data;
                putWord(data, (layer.visible ? 1U : 0U) | (layer.background ? 8U : 0U));
                putWord(data, layer.group ? 1U : 0U);
                putWord(data, layer.childLevel);
                putWord(data, 0);
                putWord(data, 0);
                putWord(data, 0);
                data.push_back(layer.opacity);
                data.insert(data.end(), 3, 0);
                putString(data, layer.name);
                chunk(0x2004, data);
            }
            if (!doc.tags.empty()) {
                std::vector<u8> data;
                putWord(data, static_cast<u32>(doc.tags.size()));
                data.insert(data.end(), 8, 0);
                for (const AseTag& tag : doc.tags) {
                    putWord(data, tag.from);
                    putWord(data, tag.to);
                    data.push_back(tag.direction);
                    putWord(data, tag.repeat);
                    data.insert(data.end(), 6 + 3 + 1, 0);
                    putString(data, tag.name);
                }
                chunk(0x2018, data);
            }
            for (const AseSlice& slice : doc.slices) {
                std::vector<u8> data;
                putDword(data, 1);
                putDword(data, (slice.center ? 1U : 0U) | (slice.pivot ? 2U : 0U));
                putDword(data, 0);
                putString(data, slice.name);
                putDword(data, 0);
                putDword(data, static_cast<u32>(slice.x));
                putDword(data, static_cast<u32>(slice.y));
                putDword(data, slice.width);
                putDword(data, slice.height);
                if (slice.center) {
                    for (const i32 value : slice.center.value_or(std::array<i32, 4>{})) {
                        putDword(data, static_cast<u32>(value));
                    }
                }
                if (slice.pivot) {
                    for (const i32 value : slice.pivot.value_or(std::array<i32, 2>{})) {
                        putDword(data, static_cast<u32>(value));
                    }
                }
                chunk(0x2022, data);
            }
        }
        for (const AseCel& cel : doc.frames[index].cels) {
            std::vector<u8> data;
            putWord(data, cel.layer);
            putWord(data, static_cast<u16>(cel.x));
            putWord(data, static_cast<u16>(cel.y));
            data.push_back(cel.opacity);
            putWord(data, cel.linkedFrame ? 1U : (cel.compressed ? 2U : 0U));
            putWord(data, static_cast<u16>(cel.zIndex));
            data.insert(data.end(), 5, 0);
            if (cel.linkedFrame) {
                putWord(data, *cel.linkedFrame);
            } else {
                putWord(data, cel.width);
                putWord(data, cel.height);
                const std::vector<u8> pixels = cel.compressed ? zlibStored(cel.pixels) : cel.pixels;
                data.insert(data.end(), pixels.begin(), pixels.end());
            }
            chunk(0x2005, data);
        }
        std::vector<u8> frame;
        putDword(frame, static_cast<u32>(chunks.size() + 16));
        putWord(frame, 0xF1FA);
        putWord(frame, count > 0xFFFF ? 0xFFFF : count);
        putWord(frame, doc.frames[index].duration);
        putWord(frame, 0);
        putDword(frame, count);
        frame.insert(frame.end(), chunks.begin(), chunks.end());
        body.insert(body.end(), frame.begin(), frame.end());
    }

    std::vector<u8> out;
    putDword(out, static_cast<u32>(body.size() + 128));
    putWord(out, 0xA5E0);
    putWord(out, static_cast<u32>(doc.frames.size()));
    putWord(out, doc.width);
    putWord(out, doc.height);
    putWord(out, doc.depth);
    putDword(out, 1); // layer opacity is valid
    putWord(out, 100);
    putDword(out, 0);
    putDword(out, 0);
    out.push_back(doc.transparentIndex);
    out.insert(out.end(), 3, 0);
    putWord(out, static_cast<u32>(doc.palette.size()));
    out.resize(128, 0);
    out.insert(out.end(), body.begin(), body.end());

    std::vector<std::byte> file(out.size());
    std::ranges::transform(out, file.begin(), [](u8 byte) { return std::byte{byte}; });
    return file;
}

} // namespace teserra::test
