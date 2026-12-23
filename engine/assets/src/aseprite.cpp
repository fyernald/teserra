#include <teserra/assets/aseprite.hpp>

#include "inflate.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

namespace teserra::assets {

namespace {

// The file format: https://github.com/aseprite/aseprite/blob/main/docs/ase-file-specs.md
constexpr u16 kFileMagic = 0xA5E0;
constexpr u16 kFrameMagic = 0xF1FA;
constexpr usize kHeaderSize = 128;
constexpr usize kFrameHeaderSize = 16;
constexpr usize kChunkHeaderSize = 6;

constexpr u16 kOldPaletteChunk = 0x0004;
constexpr u16 kLayerChunk = 0x2004;
constexpr u16 kCelChunk = 0x2005;
constexpr u16 kTagsChunk = 0x2018;
constexpr u16 kPaletteChunk = 0x2019;
constexpr u16 kSliceChunk = 0x2022;

constexpr u16 kLayerVisible = 1;
constexpr u16 kLayerBackground = 8;
constexpr u16 kHeaderLayerOpacity = 1;
constexpr u16 kImageLayer = 0;

constexpr u16 kRawCel = 0;
constexpr u16 kLinkedCel = 1;
constexpr u16 kCompressedCel = 2;

constexpr u32 kSliceNinePatch = 1;
constexpr u32 kSlicePivot = 2;

Unexpected invalid(std::string message) {
    return Unexpected(
        Error{.code = ErrorCode::InvalidData, .module = Module::Assets, .message = std::move(message)});
}

// Little-endian fields read in order from a span; a read past the end leaves zeros and marks the reader
// failed, which the caller checks once after a group of reads.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) noexcept
        : m_bytes(bytes) {}

    [[nodiscard]] bool failed() const noexcept { return m_failed; }
    [[nodiscard]] usize offset() const noexcept { return m_offset; }
    [[nodiscard]] usize remaining() const noexcept { return m_bytes.size() - m_offset; }

    [[nodiscard]] u8 byte() { return static_cast<u8>(read(1)[0]); }
    [[nodiscard]] u16 word() { return static_cast<u16>(little(read(2))); }
    [[nodiscard]] i16 shortValue() { return static_cast<i16>(word()); }
    [[nodiscard]] u32 dword() { return static_cast<u32>(little(read(4))); }
    [[nodiscard]] i32 longValue() { return static_cast<i32>(dword()); }

    [[nodiscard]] std::string string() {
        const u16 length = word();
        const std::span<const std::byte> text = take(length);
        return {reinterpret_cast<const char*>(text.data()), text.size()};
    }

    void skip(usize count) { static_cast<void>(take(count)); }

    // The next `count` bytes; empty and failed if there are fewer.
    [[nodiscard]] std::span<const std::byte> take(usize count) {
        if (m_failed || count > remaining()) {
            m_failed = true;
            m_offset = m_bytes.size();
            return {};
        }
        const std::span<const std::byte> taken = m_bytes.subspan(m_offset, count);
        m_offset += count;
        return taken;
    }

private:
    // `count` bytes, or as many zeros when they run past the end.
    [[nodiscard]] std::span<const std::byte> read(usize count) {
        const std::span<const std::byte> taken = take(count);
        return taken.empty() ? std::span<const std::byte>(kZeros.data(), count) : taken;
    }

    [[nodiscard]] static u64 little(std::span<const std::byte> bytes) noexcept {
        u64 value = 0;
        for (usize i = bytes.size(); i > 0; --i) {
            value = (value << 8U) | static_cast<u64>(bytes[i - 1]);
        }
        return value;
    }

    static constexpr std::array<std::byte, 4> kZeros{};
    std::span<const std::byte> m_bytes;
    usize m_offset = 0;
    bool m_failed = false;
};

struct Layer {
    u16 flags = 0;
    u16 type = kImageLayer;
    u16 childLevel = 0;
    u8 opacity = 255;
    bool shown = true; // visible, and so is every group above it
};

// A cel's pixels in the file's color depth, at its place on the canvas.
struct Cel {
    usize layer = 0;
    IVec2 position{0};
    u8 opacity = 255;
    i32 zIndex = 0;
    UVec2 size{0U};
    std::vector<std::byte> pixels{};
};

struct Rgba {
    u8 r = 0;
    u8 g = 0;
    u8 b = 0;
    u8 a = 0;
};

struct Decoder {
    usize depth = 32; // bits per pixel
    u8 transparentIndex = 0;
    std::array<Rgba, 256> palette{};
    // A palette chunk was read: the old ones, which files keep for old readers, have no alpha and are
    // ignored.
    bool hasPalette = false;
    std::vector<Layer> layers{};
    // Every frame's cels, for linked cels to find theirs.
    std::vector<std::vector<Cel>> cels{};

    // The color of `pixel` (depth/8 bytes) of a cel on `layer`.
    [[nodiscard]] Rgba color(const std::byte* pixel, const Layer& layer) const noexcept {
        switch (depth) {
            case 32:
                return {.r = static_cast<u8>(pixel[0]),
                        .g = static_cast<u8>(pixel[1]),
                        .b = static_cast<u8>(pixel[2]),
                        .a = static_cast<u8>(pixel[3])};
            case 16: {
                const auto value = static_cast<u8>(pixel[0]);
                return {.r = value, .g = value, .b = value, .a = static_cast<u8>(pixel[1])};
            }
            default: {
                const auto index = static_cast<u8>(pixel[0]);
                // The transparent index is a color like the others on a background layer.
                if (index == transparentIndex && (layer.flags & kLayerBackground) == 0) {
                    return {};
                }
                return palette[index];
            }
        }
    }
};

// Draws `cel` over `canvas` with `opacity` (0..255), "normal" blending in straight alpha.
void composite(ImageData& canvas, const Cel& cel, const Decoder& decoder, const Layer& layer, u32 opacity) {
    const usize bytes = decoder.depth / 8;
    for (u32 y = 0; y < cel.size.y; ++y) {
        const i64 canvasY = i64{cel.position.y} + y;
        if (canvasY < 0 || canvasY >= i64{canvas.height}) {
            continue;
        }
        for (u32 x = 0; x < cel.size.x; ++x) {
            const i64 canvasX = i64{cel.position.x} + x;
            if (canvasX < 0 || canvasX >= i64{canvas.width}) {
                continue;
            }
            const Rgba source =
                decoder.color(cel.pixels.data() + (((usize{y} * cel.size.x) + x) * bytes), layer);
            const u32 sourceAlpha = (u32{source.a} * opacity + 127) / 255;
            if (sourceAlpha == 0) {
                continue;
            }
            std::byte* const target = canvas.pixels.data() +
                                      (static_cast<usize>(canvasY) * canvas.rowPitch()) +
                                      (static_cast<usize>(canvasX) * 4);
            const u32 targetAlpha = static_cast<u8>(target[3]);
            const u32 keptAlpha = (targetAlpha * (255 - sourceAlpha) + 127) / 255;
            const u32 outAlpha = sourceAlpha + keptAlpha;
            const auto mix = [&](u8 sourceValue, std::byte targetValue) {
                return static_cast<std::byte>(((u32{sourceValue} * sourceAlpha) +
                                               (static_cast<u32>(targetValue) * keptAlpha) + (outAlpha / 2)) /
                                              outAlpha);
            };
            target[0] = mix(source.r, target[0]);
            target[1] = mix(source.g, target[1]);
            target[2] = mix(source.b, target[2]);
            target[3] = static_cast<std::byte>(outAlpha);
        }
    }
}

Result<void> readLayer(Reader& chunk, u16 headerFlags, Decoder& decoder) {
    Layer layer;
    layer.flags = chunk.word();
    layer.type = chunk.word();
    layer.childLevel = chunk.word();
    chunk.skip(4); // default width and height
    chunk.skip(2); // blend mode: every mode draws as normal for now
    const u8 opacity = chunk.byte();
    layer.opacity = (headerFlags & kHeaderLayerOpacity) != 0 ? opacity : u8{255};
    chunk.skip(3);
    static_cast<void>(chunk.string()); // the name; a tileset index or a UUID may follow, which are not read
    if (chunk.failed()) {
        return invalid(std::format("Aseprite: layer {} is cut short", decoder.layers.size()));
    }
    // A layer shows if it is visible and the group it is in (the last layer one level up) shows.
    layer.shown = (layer.flags & kLayerVisible) != 0;
    for (auto above = decoder.layers.rbegin(); layer.childLevel > 0 && above != decoder.layers.rend();
         ++above) {
        if (above->childLevel == layer.childLevel - 1) {
            layer.shown = layer.shown && above->shown;
            break;
        }
    }
    decoder.layers.push_back(layer);
    return {};
}

Result<void> readCel(Reader& chunk, usize frame, const ImageDecodeConfig& limits, Decoder& decoder) {
    Cel cel;
    cel.layer = chunk.word();
    cel.position = {chunk.shortValue(), chunk.shortValue()};
    cel.opacity = chunk.byte();
    const u16 type = chunk.word();
    cel.zIndex = chunk.shortValue();
    chunk.skip(5);
    const std::string where = std::format("Aseprite frame {}, layer {}: ", frame, cel.layer);
    if (chunk.failed() || cel.layer >= decoder.layers.size()) {
        return invalid(where + "the cel is cut short or names no layer");
    }
    if (decoder.layers[cel.layer].type != kImageLayer) {
        return {}; // groups have no pixels, and tilemap cels are left out for now
    }
    if (type == kLinkedCel) {
        const u16 linked = chunk.word();
        if (chunk.failed() || linked >= frame) {
            return invalid(std::format("{}a linked cel names frame {}", where, linked));
        }
        const std::vector<Cel>& source = decoder.cels[linked];
        const auto found = std::ranges::find(source, cel.layer, &Cel::layer);
        if (found != source.end()) {
            Cel copy = *found;
            copy.position = cel.position;
            copy.opacity = cel.opacity;
            copy.zIndex = cel.zIndex;
            decoder.cels[frame].push_back(std::move(copy));
        }
        return {};
    }
    if (type != kRawCel && type != kCompressedCel) {
        return {};
    }
    cel.size = {chunk.word(), chunk.word()};
    const usize pixelBytes = usize{cel.size.x} * cel.size.y * (decoder.depth / 8);
    if (chunk.failed()) {
        return invalid(where + "the cel has no size");
    }
    // Before any memory is taken: a broken size must not ask for gigabytes.
    if (pixelBytes > limits.maxSizeInBytes) {
        return fail(ErrorCode::Unsupported, Module::Assets, "{}the cel's {}x{} pixels are too large", where,
                    cel.size.x, cel.size.y);
    }
    if (type == kRawCel) {
        const std::span<const std::byte> raw = chunk.take(pixelBytes);
        if (chunk.failed()) {
            return invalid(std::format("{}{} bytes of pixels are missing", where, pixelBytes));
        }
        cel.pixels.assign(raw.begin(), raw.end());
        decoder.cels[frame].push_back(std::move(cel));
        return {};
    }
    cel.pixels.resize(pixelBytes);
    if (!detail::inflateExactly(chunk.take(chunk.remaining()), detail::DeflateFrame::Zlib, cel.pixels)) {
        return invalid(
            std::format("{}the cel's {}x{} pixels do not decompress", where, cel.size.x, cel.size.y));
    }
    decoder.cels[frame].push_back(std::move(cel));
    return {};
}

void readPalette(Reader& chunk, Decoder& decoder) {
    decoder.hasPalette = true;
    static_cast<void>(chunk.dword()); // the palette's new size
    const u32 first = chunk.dword();
    const u32 last = chunk.dword();
    chunk.skip(8);
    for (u32 index = first; index <= last && !chunk.failed(); ++index) {
        const u16 flags = chunk.word();
        const Rgba color{.r = chunk.byte(), .g = chunk.byte(), .b = chunk.byte(), .a = chunk.byte()};
        if ((flags & 1U) != 0) {
            static_cast<void>(chunk.string());
        }
        if (index < decoder.palette.size() && !chunk.failed()) {
            decoder.palette[index] = color;
        }
    }
}

void readOldPalette(Reader& chunk, Decoder& decoder) {
    if (decoder.hasPalette) {
        return;
    }
    const u16 packets = chunk.word();
    usize index = 0;
    for (u16 packet = 0; packet < packets && !chunk.failed(); ++packet) {
        index += chunk.byte();
        const u8 count = chunk.byte();
        const usize colors = count == 0 ? 256 : count;
        for (usize i = 0; i < colors && !chunk.failed(); ++i, ++index) {
            const Rgba color{.r = chunk.byte(), .g = chunk.byte(), .b = chunk.byte(), .a = 255};
            if (index < decoder.palette.size()) {
                decoder.palette[index] = color;
            }
        }
    }
}

Result<void> readTags(Reader& chunk, usize frameCount, AsepriteFile& file) {
    const u16 count = chunk.word();
    chunk.skip(8);
    for (u16 i = 0; i < count; ++i) {
        AsepriteTag tag;
        tag.from = chunk.word();
        tag.to = chunk.word();
        const u8 direction = chunk.byte();
        tag.repeat = chunk.word();
        chunk.skip(6 + 3 + 1);
        tag.name = chunk.string();
        if (chunk.failed() || tag.to < tag.from || tag.to >= frameCount) {
            return invalid(std::format("Aseprite: tag {} is cut short or names frames past the last", i));
        }
        tag.direction =
            direction <= 3 ? static_cast<AsepriteDirection>(direction) : AsepriteDirection::Forward;
        file.tags.push_back(std::move(tag));
    }
    return {};
}

Result<void> readSlice(Reader& chunk, AsepriteFile& file) {
    const u32 keys = chunk.dword();
    const u32 flags = chunk.dword();
    chunk.skip(4);
    AsepriteSlice slice;
    slice.name = chunk.string();
    if (keys == 0 || chunk.failed()) {
        return invalid(std::format("Aseprite: slice {} has no key", file.slices.size()));
    }
    slice.frame = chunk.dword();
    slice.position = {chunk.longValue(), chunk.longValue()};
    slice.size = {chunk.dword(), chunk.dword()};
    if ((flags & kSliceNinePatch) != 0) {
        const i32 centerX = chunk.longValue();
        const i32 centerY = chunk.longValue();
        const u32 centerWidth = chunk.dword();
        const u32 centerHeight = chunk.dword();
        const auto clampBorder = [](i64 texels) { return static_cast<u32>(std::max<i64>(texels, 0)); };
        slice.border = {clampBorder(centerX), clampBorder(centerY),
                        clampBorder(i64{slice.size.x} - centerX - centerWidth),
                        clampBorder(i64{slice.size.y} - centerY - centerHeight)};
    }
    if ((flags & kSlicePivot) != 0) {
        slice.pivot = IVec2{chunk.longValue(), chunk.longValue()};
    }
    if (chunk.failed()) {
        return invalid(std::format("Aseprite: slice '{}' is cut short", slice.name));
    }
    file.slices.push_back(std::move(slice));
    return {};
}

} // namespace

Result<AsepriteFile> readAseprite(std::span<const std::byte> bytes, const ImageDecodeConfig& limits) {
    Reader header(bytes);
    static_cast<void>(header.dword()); // the file size
    const u16 magic = header.word();
    const u16 frameCount = header.word();
    const UVec2 size{header.word(), header.word()};
    const u16 depth = header.word();
    const u32 flags = header.dword();
    header.skip(2 + 4 + 4);
    const u8 transparentIndex = header.byte();
    if (header.failed() || bytes.size() < kHeaderSize || magic != kFileMagic) {
        return invalid("Not an Aseprite file");
    }
    if (depth != 32 && depth != 16 && depth != 8) {
        return fail(ErrorCode::Unsupported, Module::Assets, "Aseprite: {}-bit color is not supported", depth);
    }
    if (size.x == 0 || size.y == 0 || size.x > limits.maxDimension || size.y > limits.maxDimension ||
        usize{size.x} * size.y * 4 * frameCount > limits.maxSizeInBytes) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Aseprite: {} frames of {}x{} pixels are too large", frameCount, size.x, size.y);
    }

    AsepriteFile file{.size = size};
    file.frames.reserve(frameCount);
    Decoder decoder{.depth = depth, .transparentIndex = transparentIndex};
    decoder.cels.resize(frameCount);
    Reader frames(bytes.subspan(kHeaderSize));
    for (usize index = 0; index < frameCount; ++index) {
        const u32 frameBytes = frames.dword();
        const u16 frameMagic = frames.word();
        const u16 oldChunks = frames.word();
        const u16 duration = frames.word();
        frames.skip(2);
        const u32 newChunks = frames.dword();
        if (frames.failed() || frameMagic != kFrameMagic || frameBytes < kFrameHeaderSize) {
            return invalid(std::format("Aseprite: frame {} has no frame header", index));
        }
        Reader frame(frames.take(frameBytes - kFrameHeaderSize));
        if (frames.failed()) {
            return invalid(std::format("Aseprite: frame {} runs past the end of the file", index));
        }
        const u32 chunks = newChunks != 0 ? newChunks : oldChunks;
        for (u32 c = 0; c < chunks; ++c) {
            const u32 chunkBytes = frame.dword();
            const u16 type = frame.word();
            if (frame.failed() || chunkBytes < kChunkHeaderSize) {
                return invalid(std::format("Aseprite: chunk {} of frame {} has no header", c, index));
            }
            Reader chunk(frame.take(chunkBytes - kChunkHeaderSize));
            if (frame.failed()) {
                return invalid(std::format("Aseprite: chunk {} of frame {} runs past its frame", c, index));
            }
            switch (type) {
                case kLayerChunk:
                    TESERRA_TRY(readLayer(chunk, static_cast<u16>(flags), decoder));
                    break;
                case kCelChunk:
                    TESERRA_TRY(readCel(chunk, index, limits, decoder));
                    break;
                case kPaletteChunk:
                    readPalette(chunk, decoder);
                    break;
                case kOldPaletteChunk:
                    readOldPalette(chunk, decoder);
                    break;
                case kTagsChunk:
                    TESERRA_TRY(readTags(chunk, frameCount, file));
                    break;
                case kSliceChunk:
                    TESERRA_TRY(readSlice(chunk, file));
                    break;
                default:
                    break; // color profiles, user data, tilesets and the rest change no pixel here
            }
        }

        // Bottom to top: by layer index plus z-index, then by z-index.
        std::vector<const Cel*> order;
        for (const Cel& cel : decoder.cels[index]) {
            order.push_back(&cel);
        }
        std::ranges::stable_sort(order, [](const Cel* a, const Cel* b) {
            const i64 orderA = static_cast<i64>(a->layer) + a->zIndex;
            const i64 orderB = static_cast<i64>(b->layer) + b->zIndex;
            return orderA != orderB ? orderA < orderB : a->zIndex < b->zIndex;
        });
        AsepriteFrame composed{.image = {.width = size.x, .height = size.y, .format = ImageFormat::Rgba8},
                               .durationMs = duration};
        composed.image.pixels.resize(composed.image.rowPitch() * size.y);
        for (const Cel* cel : order) {
            const Layer& layer = decoder.layers[cel->layer];
            if (layer.shown) {
                composite(composed.image, *cel, decoder, layer,
                          (u32{cel->opacity} * layer.opacity + 127) / 255);
            }
        }
        file.frames.push_back(std::move(composed));
    }
    return file;
}

} // namespace teserra::assets
