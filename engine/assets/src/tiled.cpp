#include <teserra/assets/tiled.hpp>

#include <teserra/assets/json.hpp>

#include "base64.hpp"
#include "inflate.hpp"
#include "json_read.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace teserra::assets {

namespace {

using detail::decodeBase64;
using detail::forEachIn;
using detail::invalid;
using detail::readBool;
using detail::readCount;
using detail::readInt;
using detail::readNumber;
using detail::readString;
using detail::unsupported;

// Bit 28 of a gid is the rotation of hexagonal maps, which is not supported (the other flags are).
constexpr u32 kGidHexRotationBit = 0x10000000U;

// Groups in groups deeper than this are taken for broken data, so the layers are not read without end.
constexpr usize kMaxGroupDepth = 64;

// Checks a gid of a tile layer or a tile object: no hexagonal rotation, and a tile of one of the map's
// tilesets unless it is 0 (no tile). `what` names it in errors: "tile (3, 2)".
Result<void> checkGid(const TiledMap& map, u32 gid, std::string_view context, std::string_view what) {
    if ((gid & kGidHexRotationBit) != 0) {
        return Unexpected(
            unsupported(context, std::format("{} has a hexagonal rotation, which is not supported", what)));
    }
    if ((gid & kTiledGidIndexMask) != 0 && map.tilesetOf(gid) == nullptr) {
        return Unexpected(invalid(context, std::format("{} has id {}, which is in no tileset", what, gid)));
    }
    return {};
}

// `filePath` is the file the properties are in, for "file" properties.
Result<TiledProperties> readProperties(JsonValue object, std::string_view context,
                                       std::string_view filePath) {
    TiledProperties properties;
    const Result<void> visited =
        forEachIn(object, "properties", context, [&](JsonValue item) -> Result<void> {
            TESERRA_TRY_ASSIGN(std::string name, readString(item, "name", context));
            const std::string where = std::format("{}: property '{}'", context, name);
            TESERRA_TRY_ASSIGN(const std::string type, readString(item, "type", where, "string"));
            const JsonValue value = item["value"];
            TiledProperty property{.name = std::move(name), .value = false};
            if (type == "bool") {
                TESERRA_TRY_ASSIGN(property.value, readBool(item, "value", where, false));
            } else if (type == "int" || type == "object") {
                TESERRA_TRY_ASSIGN(property.value,
                                   readInt(item, "value", where, std::numeric_limits<i64>::min(),
                                           std::numeric_limits<i64>::max(), 0));
            } else if (type == "float") {
                const std::optional<f64> number = value.exists() ? value.asNumber() : std::optional<f64>(0.0);
                if (!number) {
                    return Unexpected(
                        invalid(where, std::format("'value' must be a number, not {}", value.typeName())));
                }
                property.value = *number;
            } else if (type == "string" || type == "color") {
                TESERRA_TRY_ASSIGN(property.value, readString(item, "value", where, ""));
            } else if (type == "file") {
                TESERRA_TRY_ASSIGN(const std::string file, readString(item, "value", where, ""));
                if (file.empty()) {
                    property.value = file;
                } else {
                    TESERRA_TRY_ASSIGN(property.value, resolveRelativePath(filePath, file));
                }
            } else {
                return Unexpected(
                    unsupported(where, std::format("properties of type '{}' are not supported", type)));
            }
            properties.items.push_back(std::move(property));
            return {};
        });
    TESERRA_TRY(visited);
    return properties;
}

// The tileset fields shared by embedded tilesets and .tsj files; `filePath` is the file they are in.
Result<void> readObjectFields(JsonValue item, std::string_view filePath, std::string_view where,
                              TiledObject& result);

// The shapes Tiled's collision editor gives a tile: the objects of its "objectgroup", in pixels from the
// tile's top-left corner.
Result<std::vector<TiledObject>> readTileCollision(JsonValue item, std::string_view filePath,
                                                   std::string_view context) {
    std::vector<TiledObject> objects;
    const JsonValue group = item["objectgroup"];
    if (!group.exists()) {
        return objects;
    }
    const Result<void> visited = forEachIn(group, "objects", context, [&](JsonValue entry) -> Result<void> {
        TiledObject object;
        TESERRA_TRY_ASSIGN(object.id, readCount(entry, "id", context, 0, 0));
        TESERRA_TRY_ASSIGN(object.name, readString(entry, "name", context, ""));
        const std::string where = std::format("{}: collision object {}", context, object.id);
        if (entry["template"].exists()) {
            return Unexpected(unsupported(where, "a tile's collision objects cannot come from templates"));
        }
        TESERRA_TRY(readObjectFields(entry, filePath, where, object));
        if (object.shape == TiledObjectShape::Tile || object.shape == TiledObjectShape::Text) {
            return Unexpected(invalid(
                where, "a tile's collision is made of rectangles, ellipses, points, polygons and polylines"));
        }
        objects.push_back(std::move(object));
        return {};
    });
    TESERRA_TRY(visited);
    return objects;
}

Result<void> readTilesetFields(JsonValue object, std::string_view filePath, std::string_view context,
                               TiledTileset& tileset) {
    TESERRA_TRY_ASSIGN(tileset.name, readString(object, "name", context, ""));
    const std::string named =
        tileset.name.empty() ? std::string(context) : std::format("{} '{}'", context, tileset.name);
    if (!object["image"].exists()) {
        return Unexpected(unsupported(named, "tilesets of separate images are not supported; use one image"));
    }
    TESERRA_TRY_ASSIGN(const std::string image, readString(object, "image", named));
    TESERRA_TRY_ASSIGN(tileset.image, resolveRelativePath(filePath, image));
    TESERRA_TRY_ASSIGN(tileset.imageSize.x, readCount(object, "imagewidth", named, 1));
    TESERRA_TRY_ASSIGN(tileset.imageSize.y, readCount(object, "imageheight", named, 1));
    TESERRA_TRY_ASSIGN(tileset.tileSize.x, readCount(object, "tilewidth", named, 1));
    TESERRA_TRY_ASSIGN(tileset.tileSize.y, readCount(object, "tileheight", named, 1));
    if (const JsonValue offset = object["tileoffset"]; offset.exists()) {
        if (!offset.isObject()) {
            return Unexpected(
                invalid(named, std::format("'tileoffset' must be an object, not {}", offset.typeName())));
        }
        constexpr i64 kMaxOffset = 1 << 20;
        TESERRA_TRY_ASSIGN(const i64 x, readInt(offset, "x", named, -kMaxOffset, kMaxOffset, 0));
        TESERRA_TRY_ASSIGN(const i64 y, readInt(offset, "y", named, -kMaxOffset, kMaxOffset, 0));
        tileset.tileOffset = {static_cast<i32>(x), static_cast<i32>(y)};
    }
    TESERRA_TRY_ASSIGN(tileset.margin, readCount(object, "margin", named, 0, 0));
    TESERRA_TRY_ASSIGN(tileset.spacing, readCount(object, "spacing", named, 0, 0));
    TESERRA_TRY_ASSIGN(tileset.columns, readCount(object, "columns", named, 1));
    TESERRA_TRY_ASSIGN(tileset.tileCount, readCount(object, "tilecount", named, 1));
    TESERRA_TRY_ASSIGN(tileset.properties, readProperties(object, named, filePath));
    Result<void> tilesRead = forEachIn(object, "tiles", named, [&](JsonValue item) -> Result<void> {
        TESERRA_TRY_ASSIGN(const u32 id, readCount(item, "id", named, 0));
        const std::string tileContext = std::format("{}: tile {}", named, id);
        if (id >= tileset.tileCount) {
            return Unexpected(
                invalid(tileContext, std::format("the tileset has {} tiles", tileset.tileCount)));
        }
        std::vector<TiledFrame> animation;
        Result<void> framesRead =
            forEachIn(item, "animation", tileContext, [&](JsonValue frame) -> Result<void> {
                TESERRA_TRY_ASSIGN(const u32 frameTile, readCount(frame, "tileid", tileContext, 0));
                TESERRA_TRY_ASSIGN(const u32 milliseconds, readCount(frame, "duration", tileContext, 1));
                if (frameTile >= tileset.tileCount) {
                    return Unexpected(
                        invalid(tileContext,
                                std::format("an animation frame shows tile {}, and the tileset has {} tiles",
                                            frameTile, tileset.tileCount)));
                }
                animation.push_back(
                    {.tileId = frameTile, .seconds = static_cast<f32>(milliseconds) / 1000.0F});
                return {};
            });
        if (!framesRead) {
            return framesRead;
        }
        TESERRA_TRY_ASSIGN(TiledProperties properties, readProperties(item, tileContext, filePath));
        TESERRA_TRY_ASSIGN(std::vector<TiledObject> collision,
                           readTileCollision(item, filePath, tileContext));
        if (!properties.items.empty() || !animation.empty() || !collision.empty()) {
            tileset.tiles.push_back({.id = id,
                                     .properties = std::move(properties),
                                     .animation = std::move(animation),
                                     .collision = std::move(collision)});
        }
        return {};
    });
    if (!tilesRead) {
        return tilesRead;
    }
    return forEachIn(object, "wangsets", named, [&](JsonValue item) -> Result<void> {
        TiledWangSet set;
        TESERRA_TRY_ASSIGN(set.name, readString(item, "name", named, ""));
        const std::string setContext = std::format("{}: Wang set '{}'", named, set.name);
        TESERRA_TRY_ASSIGN(set.type, readString(item, "type", setContext, "mixed"));
        if (set.type != "edge" && set.type != "corner" && set.type != "mixed") {
            return Unexpected(
                invalid(setContext, std::format("'type' is edge, corner or mixed, not '{}'", set.type)));
        }
        set.colorCount = item["colors"].isArray() ? static_cast<u32>(item["colors"].size()) : 0U;
        return forEachIn(
                   item, "wangtiles", setContext,
                   [&](JsonValue entry) -> Result<void> {
                       TiledWangTile tile;
                       TESERRA_TRY_ASSIGN(tile.tileId, readCount(entry, "tileid", setContext, 0));
                       const std::string tileContext = std::format("{}: tile {}", setContext, tile.tileId);
                       if (tile.tileId >= tileset.tileCount) {
                           return Unexpected(invalid(
                               tileContext, std::format("the tileset has {} tiles", tileset.tileCount)));
                       }
                       const JsonValue ids = entry["wangid"];
                       if (!ids.isArray() || ids.size() != tile.wangId.size()) {
                           return Unexpected(invalid(tileContext, "'wangid' must be an array of 8 numbers"));
                       }
                       usize position = 0;
                       bool ok = true;
                       ids.forEach([&](JsonValue value) {
                           const std::optional<i64> color = value.asInt();
                           ok = ok && color && *color >= 0 && *color <= static_cast<i64>(set.colorCount);
                           tile.wangId[position++] =
                               color ? static_cast<u8>(std::clamp<i64>(*color, 0, 255)) : u8{0};
                       });
                       if (!ok) {
                           return Unexpected(
                               invalid(tileContext,
                                       std::format("'wangid' holds the numbers 0 to {} (the set's colors)",
                                                   set.colorCount)));
                       }
                       set.tiles.push_back(tile);
                       return {};
                   })
            .and_then([&]() -> Result<void> {
                tileset.wangSets.push_back(std::move(set));
                return {};
            });
    });
}

// The JSON document of another file of the map, at virtual path `path`; errors name it as `fileContext`.
Result<JsonDocument> readJsonFile(std::string_view path, std::string_view fileContext,
                                  const TiledFileReader& readFile) {
    Result<std::vector<std::byte>> bytes = readFile(path);
    if (!bytes) {
        return Unexpected(Error{.code = bytes.error().code,
                                .module = Module::Assets,
                                .message = std::format("{}: {}", fileContext, bytes.error().message)});
    }
    Result<JsonDocument> document = JsonDocument::parse(*bytes);
    if (!document) {
        return Unexpected(invalid(fileContext, document.error().message));
    }
    return document;
}

Result<TiledTileset> readTileset(JsonValue entry, std::string_view mapPath, usize index,
                                 const TiledFileReader& readFile) {
    const std::string context = std::format("tileset {}", index);
    TiledTileset tileset;
    TESERRA_TRY_ASSIGN(tileset.firstGid, readCount(entry, "firstgid", context, 1));
    if (!entry["source"].exists()) {
        TESERRA_TRY(readTilesetFields(entry, mapPath, context, tileset));
        return tileset;
    }
    TESERRA_TRY_ASSIGN(const std::string source, readString(entry, "source", context));
    TESERRA_TRY_ASSIGN(const std::string path, resolveRelativePath(mapPath, source));
    const std::string fileContext = std::format("tileset '{}'", path);
    if (!path.ends_with(".tsj") && !path.ends_with(".json")) {
        return Unexpected(unsupported(fileContext, "only JSON tilesets (.tsj) are supported, not TSX"));
    }
    if (!readFile) {
        return Unexpected(unsupported(fileContext, "external tilesets need a file reader"));
    }
    TESERRA_TRY_ASSIGN(const JsonDocument document, readJsonFile(path, fileContext, readFile));
    TESERRA_TRY(readTilesetFields(document.root(), path, fileContext, tileset));
    tileset.source = path;
    return tileset;
}

// The most that a deflate stream can grow when decoded: a match of 258 bytes takes at least two bits.
constexpr usize kMaxDeflateRatio = 1032;

// The gids of `data`, `size.x` by `size.y`: a CSV array of numbers, or base64 text of little-endian 32-bit
// gids, compressed with zlib or gzip or not at all, as the tile layer `layer` says. `data` is the layer's own
// data, or that of one of its chunks in an infinite map.
Result<std::vector<u32>> readLayerData(JsonValue layer, JsonValue data, UVec2 size,
                                       std::string_view context) {
    const usize count = static_cast<usize>(size.x) * size.y;
    TESERRA_TRY_ASSIGN(const std::string encoding, readString(layer, "encoding", context, "csv"));
    TESERRA_TRY_ASSIGN(const std::string compression, readString(layer, "compression", context, ""));
    std::vector<u32> gids;
    if (encoding == "csv") {
        if (!compression.empty()) {
            return Unexpected(
                invalid(context, std::format("CSV layer data cannot have '{}' compression", compression)));
        }
        if (!data.isArray()) {
            return Unexpected(
                invalid(context, std::format("'data' must be an array, not {}", data.typeName())));
        }
        if (data.size() != count) {
            return Unexpected(invalid(context, std::format("'data' has {} tiles, not {} ({}x{})", data.size(),
                                                           count, size.x, size.y)));
        }
        gids.reserve(count);
        Result<void> result;
        data.forEach([&](JsonValue element) {
            const std::optional<i64> gid = element.asInt();
            if (!gid || *gid < 0 || *gid > std::numeric_limits<u32>::max()) {
                result =
                    Unexpected(invalid(context, std::format("tile ({}, {}) is not a tile id",
                                                            gids.size() % size.x, gids.size() / size.x)));
                return false;
            }
            gids.push_back(static_cast<u32>(*gid));
            return true;
        });
        TESERRA_TRY(result);
        return gids;
    }
    if (encoding != "base64") {
        return Unexpected(unsupported(context, std::format("'{}' layer data is not supported", encoding)));
    }
    if (compression == "zstd") {
        return Unexpected(unsupported(
            context,
            "zstd layer data is not supported; save tile layers as CSV or with zlib or gzip compression"));
    }
    if (!compression.empty() && compression != "zlib" && compression != "gzip") {
        return Unexpected(
            invalid(context, std::format("no layer data compression is called '{}'", compression)));
    }
    const std::optional<std::string_view> text = data.asString();
    if (!text) {
        return Unexpected(
            invalid(context, std::format("base64 'data' must be a string, not {}", data.typeName())));
    }
    std::optional<std::vector<std::byte>> encoded = decodeBase64(*text);
    if (!encoded) {
        return Unexpected(invalid(context, "'data' is not base64 text"));
    }
    // The sizes are checked before anything of the layer's size is allocated: width and height come from the
    // file, and their product can be far more than the data holds.
    std::vector<std::byte> bytes;
    if (compression.empty()) {
        if (encoded->size() % sizeof(u32) != 0 || encoded->size() / sizeof(u32) != count) {
            return Unexpected(
                invalid(context, std::format("'data' has {} bytes, not {} for {}x{} tiles", encoded->size(),
                                             count * sizeof(u32), size.x, size.y)));
        }
        bytes = std::move(*encoded);
    } else {
        const auto notCompressed = [&] {
            return Unexpected(invalid(
                context, std::format("'data' is not {} data of {}x{} tiles", compression, size.x, size.y)));
        };
        // No deflate stream decodes to more than kMaxDeflateRatio times its size.
        if (count > encoded->size() * kMaxDeflateRatio / sizeof(u32)) {
            return notCompressed();
        }
        bytes.resize(count * sizeof(u32));
        if (!detail::inflateExactly(
                *encoded, compression == "zlib" ? detail::DeflateFrame::Zlib : detail::DeflateFrame::Gzip,
                bytes)) {
            return notCompressed();
        }
    }
    gids.reserve(count);
    for (usize at = 0; at < bytes.size(); at += sizeof(u32)) {
        gids.push_back(std::to_integer<u32>(bytes[at]) | (std::to_integer<u32>(bytes[at + 1]) << 8U) |
                       (std::to_integer<u32>(bytes[at + 2]) << 16U) |
                       (std::to_integer<u32>(bytes[at + 3]) << 24U));
    }
    return gids;
}

// The sRGB value of a channel, 0 to 255, as a linear one (IEC 61966-2-1).
f32 linearFromSrgb(u32 channel) {
    const f32 value = static_cast<f32>(channel) / 255.0F;
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

// A color member, "#RRGGBB" or "#AARRGGBB" in sRGB, as a linear Color; `fallback` when it is missing.
Result<Color> readColor(JsonValue object, std::string_view key, std::string_view context, Color fallback) {
    if (!object[key].exists()) {
        return fallback;
    }
    TESERRA_TRY_ASSIGN(const std::string text, readString(object, key, context));
    const std::string_view digits = std::string_view(text).substr(text.starts_with('#') ? 1 : 0);
    u32 value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
    if ((digits.size() != 6 && digits.size() != 8) || error != std::errc{} ||
        end != digits.data() + digits.size()) {
        return Unexpected(
            invalid(context, std::format("'{}' is '{}', not a color like #RRGGBB or #AARRGGBB", key, text)));
    }
    const u32 alpha = digits.size() == 8 ? value >> 24U : 0xFFU;
    return Color{.r = linearFromSrgb((value >> 16U) & 0xFFU),
                 .g = linearFromSrgb((value >> 8U) & 0xFFU),
                 .b = linearFromSrgb(value & 0xFFU),
                 .a = static_cast<f32>(alpha) / 255.0F};
}

// What every kind of layer has. A layer in a group has them combined with the group's, as Tiled draws it.
struct LayerFields {
    std::string name{};
    bool visible = true;
    f32 opacity = 1.0F;
    Vec2 offset{0.0F};
    Vec2 parallax{1.0F};
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
};

// The fields of the layer `object` combined with those of its `group` (nullptr at the top of the map); `kind`
// names the layer in errors about its name.
Result<LayerFields> readLayerFields(JsonValue object, std::string_view kind, const LayerFields* group) {
    LayerFields own;
    TESERRA_TRY_ASSIGN(own.name, readString(object, "name", kind, ""));
    if (group != nullptr) {
        own.name = std::format("{}/{}", group->name, own.name);
    }
    const std::string context = std::format("layer '{}'", own.name);
    TESERRA_TRY_ASSIGN(own.visible, readBool(object, "visible", context, true));
    TESERRA_TRY_ASSIGN(own.opacity, readNumber(object, "opacity", context, 1.0F));
    TESERRA_TRY_ASSIGN(own.offset.x, readNumber(object, "offsetx", context, 0.0F));
    TESERRA_TRY_ASSIGN(own.offset.y, readNumber(object, "offsety", context, 0.0F));
    TESERRA_TRY_ASSIGN(own.parallax.x, readNumber(object, "parallaxx", context, 1.0F));
    TESERRA_TRY_ASSIGN(own.parallax.y, readNumber(object, "parallaxy", context, 1.0F));
    TESERRA_TRY_ASSIGN(own.tint, readColor(object, "tintcolor", context, own.tint));
    if (group == nullptr) {
        return own;
    }
    own.visible = group->visible && own.visible;
    own.opacity *= group->opacity;
    own.offset += group->offset;
    own.parallax *= group->parallax;
    own.tint = Color{.r = group->tint.r * own.tint.r,
                     .g = group->tint.g * own.tint.g,
                     .b = group->tint.b * own.tint.b,
                     .a = group->tint.a * own.tint.a};
    return own;
}

// Gives a layer of any kind its `fields`; returns the context of its errors ("layer 'background/hills'").
template <typename Layer>
std::string takeFields(LayerFields fields, Layer& layer) {
    layer.name = std::move(fields.name);
    layer.visible = fields.visible;
    layer.opacity = fields.opacity;
    layer.offset = fields.offset;
    layer.parallax = fields.parallax;
    layer.tint = fields.tint;
    return std::format("layer '{}'", layer.name);
}

// A chunk of a tile layer of an infinite map, in Tiled's tile coordinates.
struct TileChunk {
    IVec2 start{0};
    UVec2 size{0U};
    std::vector<u32> gids{};
};

// Chunks further from tile (0, 0) than this, in tiles, are taken for broken data.
constexpr i64 kMaxChunkCoordinate = i64{1} << 24U;

// The most tiles the grid around the chunks of one layer holds. The grid is allocated whole, with the tiles
// between chunks empty, so chunks far apart would take memory that no level needs: 2^24 tiles (64 MiB of
// gids) is a square of 4096 tiles on a side.
constexpr i64 kMaxInfiniteLayerTiles = i64{1} << 24U;

// The chunks of a tile layer of an infinite map. Each chunk's data is read before any grid is allocated, so
// the memory taken is bounded by the file.
Result<std::vector<TileChunk>> readChunks(JsonValue object, std::string_view context) {
    std::vector<TileChunk> chunks;
    const Result<void> visited = forEachIn(object, "chunks", context, [&](JsonValue item) -> Result<void> {
        TileChunk chunk;
        const std::string numbered = std::format("{}: chunk {}", context, chunks.size());
        TESERRA_TRY_ASSIGN(const i64 x,
                           readInt(item, "x", numbered, -kMaxChunkCoordinate, kMaxChunkCoordinate));
        TESERRA_TRY_ASSIGN(const i64 y,
                           readInt(item, "y", numbered, -kMaxChunkCoordinate, kMaxChunkCoordinate));
        chunk.start = IVec2{static_cast<i32>(x), static_cast<i32>(y)};
        const std::string where = std::format("{}: chunk ({}, {})", context, x, y);
        TESERRA_TRY_ASSIGN(chunk.size.x, readCount(item, "width", where, 1));
        TESERRA_TRY_ASSIGN(chunk.size.y, readCount(item, "height", where, 1));
        TESERRA_TRY_ASSIGN(chunk.gids, readLayerData(object, item["data"], chunk.size, where));
        chunks.push_back(std::move(chunk));
        return {};
    });
    TESERRA_TRY(visited);
    return chunks;
}

// The chunks of an infinite map's tile layer as one grid around all of them, into `layer`: its start, size
// and gids. A layer without chunks is empty: size 0 at tile (0, 0).
Result<void> readChunkedTiles(JsonValue object, std::string_view context, TiledTileLayer& layer) {
    TESERRA_TRY_ASSIGN(const std::vector<TileChunk> chunks, readChunks(object, context));
    if (chunks.empty()) {
        return {};
    }
    // In i64: a chunk may start near kMaxChunkCoordinate and be as wide as the largest i32.
    i64 left = std::numeric_limits<i64>::max();
    i64 top = std::numeric_limits<i64>::max();
    i64 right = std::numeric_limits<i64>::min();
    i64 bottom = std::numeric_limits<i64>::min();
    for (const TileChunk& chunk : chunks) {
        left = std::min<i64>(left, chunk.start.x);
        top = std::min<i64>(top, chunk.start.y);
        right = std::max(right, i64{chunk.start.x} + chunk.size.x);
        bottom = std::max(bottom, i64{chunk.start.y} + chunk.size.y);
    }
    const i64 width = right - left;
    const i64 height = bottom - top;
    if (width > kMaxInfiniteLayerTiles / height) {
        return Unexpected(unsupported(
            context, std::format("its chunks span {}x{} tiles from tile ({}, {}), more than the {} tiles a "
                                 "layer of an infinite map holds; keep its tiles closer together",
                                 width, height, left, top, kMaxInfiniteLayerTiles)));
    }
    // Both are at most kMaxInfiniteLayerTiles now, and the corner within kMaxChunkCoordinate of (0, 0).
    layer.start = IVec2{static_cast<i32>(left), static_cast<i32>(top)};
    layer.size = UVec2{static_cast<u32>(width), static_cast<u32>(height)};
    const usize count = static_cast<usize>(width) * static_cast<usize>(height);
    layer.gids.assign(count, 0U);
    std::vector<bool> covered(count, false);
    for (const TileChunk& chunk : chunks) {
        const auto column0 = static_cast<usize>(chunk.start.x - left);
        const auto row0 = static_cast<usize>(chunk.start.y - top);
        for (u32 row = 0; row < chunk.size.y; ++row) {
            for (u32 column = 0; column < chunk.size.x; ++column) {
                const usize at = ((row0 + row) * layer.size.x) + column0 + column;
                if (covered[at]) {
                    return Unexpected(
                        invalid(context, std::format("chunk ({}, {}) overlaps another chunk at tile ({}, {})",
                                                     chunk.start.x, chunk.start.y,
                                                     i64{chunk.start.x} + column, i64{chunk.start.y} + row)));
                }
                covered[at] = true;
                layer.gids[at] = chunk.gids[(static_cast<usize>(row) * chunk.size.x) + column];
            }
        }
    }
    return {};
}

Result<TiledTileLayer> readTileLayer(JsonValue object, const TiledMap& map, std::string_view mapPath,
                                     const LayerFields* group) {
    TiledTileLayer layer;
    TESERRA_TRY_ASSIGN(LayerFields fields, readLayerFields(object, "a tile layer", group));
    const std::string context = takeFields(std::move(fields), layer);
    TESERRA_TRY_ASSIGN(layer.properties, readProperties(object, context, mapPath));

    if (map.infinite) {
        TESERRA_TRY(readChunkedTiles(object, context, layer));
    } else {
        TESERRA_TRY_ASSIGN(layer.size.x, readCount(object, "width", context, 1));
        TESERRA_TRY_ASSIGN(layer.size.y, readCount(object, "height", context, 1));
        TESERRA_TRY_ASSIGN(layer.gids, readLayerData(object, object["data"], layer.size, context));
    }
    for (usize i = 0; i < layer.gids.size(); ++i) {
        const i64 column = layer.start.x + static_cast<i64>(i % layer.size.x);
        const i64 row = layer.start.y + static_cast<i64>(i / layer.size.x);
        TESERRA_TRY(checkGid(map, layer.gids[i], context, std::format("tile ({}, {})", column, row)));
    }
    return layer;
}

// The points of a polygon or polyline object, relative to its position; at least `minimum` of them.
Result<std::vector<Vec2>> readPoints(JsonValue object, std::string_view key, std::string_view where,
                                     usize minimum) {
    std::vector<Vec2> points;
    const Result<void> visited = forEachIn(object, key, where, [&](JsonValue item) -> Result<void> {
        Vec2 point{0.0F};
        TESERRA_TRY_ASSIGN(point.x, readNumber(item, "x", where, 0.0F));
        TESERRA_TRY_ASSIGN(point.y, readNumber(item, "y", where, 0.0F));
        points.push_back(point);
        return {};
    });
    TESERRA_TRY(visited);
    if (points.size() < minimum) {
        return Unexpected(invalid(
            where, std::format("a {} needs at least {} points, not {}", key, minimum, points.size())));
    }
    return points;
}

// The map's file and what reads its other files: external tilesets and templates.
struct MapFiles {
    std::string_view mapPath;
    const TiledFileReader* readFile = nullptr;
    // The object of each template read so far, by virtual path, with its tile among the map's tilesets: a
    // template is read once however many objects are placed from it.
    std::map<std::string, TiledObject, std::less<>> templates{};
};

// A member that names one of `choices`, whose first is taken when it is missing.
template <typename Enum, usize N>
Result<Enum> readChoice(JsonValue object, std::string_view key, std::string_view context,
                        const std::array<std::pair<std::string_view, Enum>, N>& choices) {
    TESERRA_TRY_ASSIGN(const std::string name, readString(object, key, context, choices[0].first));
    const auto it = std::ranges::find(choices, name, &std::pair<std::string_view, Enum>::first);
    if (it == choices.end()) {
        std::string names;
        for (const auto& choice : choices) {
            names += names.empty() ? "" : ", ";
            names += choice.first;
        }
        return Unexpected(invalid(context, std::format("'{}' is '{}', not one of {}", key, name, names)));
    }
    return it->second;
}

// The "text" of a text object.
Result<TiledText> readText(JsonValue object, std::string_view where) {
    if (!object.isObject()) {
        return Unexpected(invalid(where, std::format("'text' must be an object, not {}", object.typeName())));
    }
    TiledText text;
    TESERRA_TRY_ASSIGN(text.text, readString(object, "text", where, ""));
    TESERRA_TRY_ASSIGN(text.fontFamily, readString(object, "fontfamily", where, text.fontFamily));
    TESERRA_TRY_ASSIGN(text.pixelSize, readCount(object, "pixelsize", where, 1, text.pixelSize));
    TESERRA_TRY_ASSIGN(text.wrap, readBool(object, "wrap", where, text.wrap));
    TESERRA_TRY_ASSIGN(text.color, readColor(object, "color", where, text.color));
    TESERRA_TRY_ASSIGN(text.bold, readBool(object, "bold", where, text.bold));
    TESERRA_TRY_ASSIGN(text.italic, readBool(object, "italic", where, text.italic));
    TESERRA_TRY_ASSIGN(text.underline, readBool(object, "underline", where, text.underline));
    TESERRA_TRY_ASSIGN(text.strikeout, readBool(object, "strikeout", where, text.strikeout));
    TESERRA_TRY_ASSIGN(text.kerning, readBool(object, "kerning", where, text.kerning));
    constexpr std::array<std::pair<std::string_view, TiledTextAlign>, 4> kAligns{{
        {"left", TiledTextAlign::Left},
        {"center", TiledTextAlign::Center},
        {"right", TiledTextAlign::Right},
        {"justify", TiledTextAlign::Justify},
    }};
    constexpr std::array<std::pair<std::string_view, TiledTextVerticalAlign>, 3> kVerticalAligns{{
        {"top", TiledTextVerticalAlign::Top},
        {"center", TiledTextVerticalAlign::Center},
        {"bottom", TiledTextVerticalAlign::Bottom},
    }};
    TESERRA_TRY_ASSIGN(text.align, readChoice(object, "halign", where, kAligns));
    TESERRA_TRY_ASSIGN(text.verticalAlign, readChoice(object, "valign", where, kVerticalAligns));
    return text;
}

// The members that give an object its shape. An object with none of them keeps the shape it has: a
// rectangle, or its template's shape.
constexpr std::array<std::string_view, 6> kShapeKeys{"ellipse",  "point", "polygon",
                                                     "polyline", "gid",   "text"};

// The shape of an object and what only that shape has: its points, its tile or its text. A tile's gid is
// checked against the map's tilesets once the object is whole (checkObjectTile()).
Result<void> readShape(JsonValue item, std::string_view where, TiledObject& result) {
    if (std::ranges::none_of(kShapeKeys, [&](std::string_view key) { return item[key].exists(); })) {
        return {};
    }
    result.shape = TiledObjectShape::Rectangle;
    result.points.clear();
    result.gid = 0;
    result.text = {};
    TESERRA_TRY_ASSIGN(const bool ellipse, readBool(item, "ellipse", where, false));
    TESERRA_TRY_ASSIGN(const bool point, readBool(item, "point", where, false));
    if (ellipse) {
        result.shape = TiledObjectShape::Ellipse;
    } else if (point) {
        result.shape = TiledObjectShape::Point;
    } else if (item["polygon"].exists()) {
        result.shape = TiledObjectShape::Polygon;
        TESERRA_TRY_ASSIGN(result.points, readPoints(item, "polygon", where, 3));
    } else if (item["polyline"].exists()) {
        result.shape = TiledObjectShape::Polyline;
        TESERRA_TRY_ASSIGN(result.points, readPoints(item, "polyline", where, 2));
    } else if (item["gid"].exists()) {
        result.shape = TiledObjectShape::Tile;
        TESERRA_TRY_ASSIGN(const i64 gid, readInt(item, "gid", where, 1, std::numeric_limits<u32>::max()));
        result.gid = static_cast<u32>(gid);
    } else if (item["text"].exists()) {
        result.shape = TiledObjectShape::Text;
        TESERRA_TRY_ASSIGN(result.text, readText(item["text"], where));
    }
    return {};
}

// The fields `item` sets over those `result` has: all of them for an object of its own, and those the map
// changes for an object placed from a template. Properties are kept by name, the item's over the template's.
// `filePath` is the file the item is in, for "file" properties.
Result<void> readObjectFields(JsonValue item, std::string_view filePath, std::string_view where,
                              TiledObject& result) {
    TESERRA_TRY(readShape(item, where, result));
    // Tiled 1.9 renamed "type" to "class".
    TESERRA_TRY_ASSIGN(result.type,
                       readString(item, item["class"].exists() ? "class" : "type", where, result.type));
    TESERRA_TRY_ASSIGN(result.position.x, readNumber(item, "x", where, result.position.x));
    TESERRA_TRY_ASSIGN(result.position.y, readNumber(item, "y", where, result.position.y));
    TESERRA_TRY_ASSIGN(result.size.x, readNumber(item, "width", where, result.size.x));
    TESERRA_TRY_ASSIGN(result.size.y, readNumber(item, "height", where, result.size.y));
    TESERRA_TRY_ASSIGN(result.rotation, readNumber(item, "rotation", where, result.rotation));
    TESERRA_TRY_ASSIGN(result.visible, readBool(item, "visible", where, result.visible));
    TESERRA_TRY_ASSIGN(TiledProperties own, readProperties(item, where, filePath));
    for (TiledProperty& property : own.items) {
        const auto it = std::ranges::find(result.properties.items, property.name, &TiledProperty::name);
        if (it != result.properties.items.end()) {
            *it = std::move(property);
        } else {
            result.properties.items.push_back(std::move(property));
        }
    }
    return {};
}

// A tile object's tile: one of a tileset of the map, not 0.
Result<void> checkObjectTile(const TiledMap& map, std::string_view where, const TiledObject& object) {
    if (object.shape != TiledObjectShape::Tile) {
        return {};
    }
    TESERRA_TRY(checkGid(map, object.gid, where, "its tile"));
    if ((object.gid & kTiledGidIndexMask) == 0) {
        return Unexpected(invalid(where, "a tile object needs a tile"));
    }
    return {};
}

// A template's tile, whose gid counts from the template's own "tileset" entry, as a gid of the map's copy
// of that tileset: Tiled adds a template's tileset to the map that uses it.
Result<u32> templateGid(JsonValue root, std::string_view templatePath, std::string_view context, u32 gid,
                        const TiledMap& map) {
    const JsonValue entry = root["tileset"];
    if (!entry.isObject()) {
        return Unexpected(invalid(context, "a template of a tile object needs its 'tileset'"));
    }
    TESERRA_TRY_ASSIGN(const u32 firstGid, readCount(entry, "firstgid", context, 1));
    if (!entry["source"].exists()) {
        return Unexpected(unsupported(context, "the tileset of a template must be an external .tsj file"));
    }
    TESERRA_TRY_ASSIGN(const std::string source, readString(entry, "source", context));
    TESERRA_TRY_ASSIGN(const std::string path, resolveRelativePath(templatePath, source));
    const auto tileset = std::ranges::find(map.tilesets, path, &TiledTileset::source);
    if (tileset == map.tilesets.end()) {
        return Unexpected(invalid(
            context,
            std::format("its tileset '{}' is not one of the map's tilesets; add it to the map", path)));
    }
    const u32 index = gid & kTiledGidIndexMask;
    if (index < firstGid || index - firstGid >= tileset->tileCount) {
        return Unexpected(invalid(context, std::format("its tile has id {}, which is not one of the {} tiles "
                                                       "of its tileset (ids {} to {})",
                                                       index, tileset->tileCount, firstGid,
                                                       u64{firstGid} + tileset->tileCount - 1)));
    }
    return (index - firstGid + tileset->firstGid) | (gid & ~kTiledGidIndexMask);
}

// The object of the template that `item` is placed from, with its tile among the map's tilesets; read once
// per map. Errors name the template's file.
Result<TiledObject> templateObject(JsonValue item, std::string_view where, const TiledMap& map,
                                   MapFiles& files) {
    TESERRA_TRY_ASSIGN(const std::string source, readString(item, "template", where));
    TESERRA_TRY_ASSIGN(const std::string path, resolveRelativePath(files.mapPath, source));
    if (const auto known = files.templates.find(path); known != files.templates.end()) {
        return known->second;
    }
    const std::string fileContext = std::format("template '{}'", path);
    if (!path.ends_with(".tj") && !path.ends_with(".json")) {
        return Unexpected(unsupported(
            fileContext,
            "only JSON templates (.tj) are supported, not TX; save the template as JSON in Tiled"));
    }
    if (files.readFile == nullptr || !*files.readFile) {
        return Unexpected(unsupported(fileContext, "templates need a file reader"));
    }
    TESERRA_TRY_ASSIGN(const JsonDocument document, readJsonFile(path, fileContext, *files.readFile));
    const JsonValue root = document.root();
    const JsonValue object = root["object"];
    if (!object.isObject()) {
        return Unexpected(
            invalid(fileContext, std::format("'object' must be an object, not {}", object.typeName())));
    }
    TiledObject result;
    result.templatePath = path;
    TESERRA_TRY_ASSIGN(result.name, readString(object, "name", fileContext, ""));
    TESERRA_TRY(readObjectFields(object, path, fileContext, result));
    if (result.shape == TiledObjectShape::Tile) {
        TESERRA_TRY_ASSIGN(result.gid, templateGid(root, path, fileContext, result.gid, map));
    }
    files.templates.emplace(path, result);
    return result;
}

Result<TiledObjectLayer> readObjectLayer(JsonValue object, const TiledMap& map, MapFiles& files,
                                         const LayerFields* group) {
    TiledObjectLayer layer;
    TESERRA_TRY_ASSIGN(LayerFields fields, readLayerFields(object, "an object layer", group));
    const std::string context = takeFields(std::move(fields), layer);
    TESERRA_TRY_ASSIGN(layer.properties, readProperties(object, context, files.mapPath));
    const Result<void> visited = forEachIn(object, "objects", context, [&](JsonValue item) -> Result<void> {
        TiledObject result;
        TESERRA_TRY_ASSIGN(const u32 id, readCount(item, "id", context, 0, 0));
        if (item["template"].exists()) {
            TESERRA_TRY_ASSIGN(result,
                               templateObject(item, std::format("{}: object {}", context, id), map, files));
        }
        result.id = id;
        TESERRA_TRY_ASSIGN(result.name, readString(item, "name", context, result.name));
        const std::string where = std::format("{}: object {} '{}'", context, result.id, result.name);
        TESERRA_TRY(readObjectFields(item, files.mapPath, where, result));
        TESERRA_TRY(checkObjectTile(map, where, result));
        layer.objects.push_back(std::move(result));
        return {};
    });
    TESERRA_TRY(visited);
    return layer;
}

Result<TiledImageLayer> readImageLayer(JsonValue object, std::string_view mapPath, const LayerFields* group) {
    TiledImageLayer layer;
    TESERRA_TRY_ASSIGN(LayerFields fields, readLayerFields(object, "an image layer", group));
    const std::string context = takeFields(std::move(fields), layer);
    TESERRA_TRY_ASSIGN(const std::string image, readString(object, "image", context, ""));
    if (!image.empty()) {
        TESERRA_TRY_ASSIGN(layer.image, resolveRelativePath(mapPath, image));
    }
    TESERRA_TRY_ASSIGN(layer.repeatX, readBool(object, "repeatx", context, false));
    TESERRA_TRY_ASSIGN(layer.repeatY, readBool(object, "repeaty", context, false));
    TESERRA_TRY_ASSIGN(layer.properties, readProperties(object, context, mapPath));
    return layer;
}

// Reads the "layers" of `parent`, the map or a group (`group`, nullptr for the map), into `map`; the layers
// of groups in their place. `depth` counts the groups around them.
Result<void> readLayers(JsonValue parent, std::string_view context, TiledMap& map, MapFiles& files,
                        const LayerFields* group, usize depth) {
    return forEachIn(parent, "layers", context, [&](JsonValue layer) -> Result<void> {
        TESERRA_TRY_ASSIGN(const std::string type, readString(layer, "type", "a layer"));
        // Groups are flattened, so the layers read so far are the ones below this one.
        const auto order =
            static_cast<u32>(map.tileLayers.size() + map.objectLayers.size() + map.imageLayers.size());
        if (type == "tilelayer") {
            TESERRA_TRY_ASSIGN(TiledTileLayer tiles, readTileLayer(layer, map, files.mapPath, group));
            tiles.order = order;
            map.tileLayers.push_back(std::move(tiles));
            return {};
        }
        if (type == "objectgroup") {
            TESERRA_TRY_ASSIGN(TiledObjectLayer objects, readObjectLayer(layer, map, files, group));
            objects.order = order;
            map.objectLayers.push_back(std::move(objects));
            return {};
        }
        if (type == "imagelayer") {
            TESERRA_TRY_ASSIGN(TiledImageLayer image, readImageLayer(layer, files.mapPath, group));
            image.order = order;
            map.imageLayers.push_back(std::move(image));
            return {};
        }
        TESERRA_TRY_ASSIGN(const LayerFields fields, readLayerFields(layer, "a layer", group));
        const std::string where = std::format("layer '{}'", fields.name);
        if (type != "group") {
            return Unexpected(invalid(where, std::format("no layer type is called '{}'", type)));
        }
        if (depth == kMaxGroupDepth) {
            return Unexpected(
                invalid(where, std::format("groups are nested more than {} deep", kMaxGroupDepth)));
        }
        return readLayers(layer, where, map, files, &fields, depth + 1);
    });
}

Result<TiledMap> readMap(JsonValue root, std::string_view mapPath, const TiledFileReader& readFile) {
    constexpr std::string_view kMap = "map";
    if (!root.isObject()) {
        return Unexpected(invalid(kMap, std::format("the file holds {}, not an object", root.typeName())));
    }
    constexpr std::array<std::pair<std::string_view, TiledOrientation>, 4> kOrientations{{
        {"orthogonal", TiledOrientation::Orthogonal},
        {"isometric", TiledOrientation::Isometric},
        {"staggered", TiledOrientation::Staggered},
        {"hexagonal", TiledOrientation::Hexagonal},
    }};
    constexpr std::array<std::pair<std::string_view, TiledStaggerAxis>, 2> kStaggerAxes{{
        {"y", TiledStaggerAxis::Y},
        {"x", TiledStaggerAxis::X},
    }};
    constexpr std::array<std::pair<std::string_view, TiledStaggerIndex>, 2> kStaggerIndices{{
        {"odd", TiledStaggerIndex::Odd},
        {"even", TiledStaggerIndex::Even},
    }};
    TiledMap map;
    TESERRA_TRY_ASSIGN(map.orientation, readChoice(root, "orientation", kMap, kOrientations));
    if (map.orientation == TiledOrientation::Staggered || map.orientation == TiledOrientation::Hexagonal) {
        TESERRA_TRY_ASSIGN(map.staggerAxis, readChoice(root, "staggeraxis", kMap, kStaggerAxes));
        TESERRA_TRY_ASSIGN(map.staggerIndex, readChoice(root, "staggerindex", kMap, kStaggerIndices));
    }
    TESERRA_TRY_ASSIGN(map.infinite, readBool(root, "infinite", kMap, false));
    TESERRA_TRY_ASSIGN(map.size.x, readCount(root, "width", kMap, 1));
    TESERRA_TRY_ASSIGN(map.size.y, readCount(root, "height", kMap, 1));
    TESERRA_TRY_ASSIGN(map.tileSize.x, readCount(root, "tilewidth", kMap, 1));
    TESERRA_TRY_ASSIGN(map.tileSize.y, readCount(root, "tileheight", kMap, 1));
    if (map.orientation == TiledOrientation::Hexagonal) {
        // The side runs along the stagger axis, inside the tile.
        const u32 across = map.staggerAxis == TiledStaggerAxis::Y ? map.tileSize.y : map.tileSize.x;
        TESERRA_TRY_ASSIGN(map.hexSideLength, readCount(root, "hexsidelength", kMap, 0, 0));
        if (map.hexSideLength >= across) {
            return Unexpected(invalid(kMap, std::format("'hexsidelength' is {}, and a hexagon's side must be "
                                                        "shorter than the tile, {} pixels",
                                                        map.hexSideLength, across)));
        }
    }
    TESERRA_TRY_ASSIGN(map.parallaxOrigin.x, readNumber(root, "parallaxoriginx", kMap, 0.0F));
    TESERRA_TRY_ASSIGN(map.parallaxOrigin.y, readNumber(root, "parallaxoriginy", kMap, 0.0F));
    TESERRA_TRY_ASSIGN(map.properties, readProperties(root, kMap, mapPath));

    const Result<void> visited = forEachIn(root, "tilesets", kMap, [&](JsonValue entry) -> Result<void> {
        TESERRA_TRY_ASSIGN(TiledTileset tileset, readTileset(entry, mapPath, map.tilesets.size(), readFile));
        map.tilesets.push_back(std::move(tileset));
        return {};
    });
    TESERRA_TRY(visited);
    std::ranges::sort(map.tilesets, {}, &TiledTileset::firstGid);

    MapFiles files{.mapPath = mapPath, .readFile = &readFile};
    TESERRA_TRY(readLayers(root, kMap, map, files, nullptr, 0));
    return map;
}

} // namespace

const TiledProperty* TiledProperties::find(std::string_view name) const noexcept {
    const auto it = std::ranges::find(items, name, &TiledProperty::name);
    return it != items.end() ? &*it : nullptr;
}

std::optional<bool> TiledProperties::getBool(std::string_view name) const noexcept {
    const TiledProperty* property = find(name);
    const bool* value = property != nullptr ? std::get_if<bool>(&property->value) : nullptr;
    return value != nullptr ? std::optional<bool>(*value) : std::nullopt;
}

std::optional<i64> TiledProperties::getInt(std::string_view name) const noexcept {
    const TiledProperty* property = find(name);
    const i64* value = property != nullptr ? std::get_if<i64>(&property->value) : nullptr;
    return value != nullptr ? std::optional<i64>(*value) : std::nullopt;
}

std::optional<f64> TiledProperties::getNumber(std::string_view name) const noexcept {
    const TiledProperty* property = find(name);
    if (property == nullptr) {
        return std::nullopt;
    }
    if (const f64* real = std::get_if<f64>(&property->value)) {
        return *real;
    }
    if (const i64* integer = std::get_if<i64>(&property->value)) {
        return static_cast<f64>(*integer);
    }
    return std::nullopt;
}

std::optional<std::string_view> TiledProperties::getString(std::string_view name) const noexcept {
    const TiledProperty* property = find(name);
    const std::string* value = property != nullptr ? std::get_if<std::string>(&property->value) : nullptr;
    return value != nullptr ? std::optional<std::string_view>(*value) : std::nullopt;
}

const TiledProperties* TiledTileset::tileProperties(u32 id) const noexcept {
    const auto it = std::ranges::find(tiles, id, &TiledTile::id);
    return it != tiles.end() ? &it->properties : nullptr;
}

const TiledTileset* TiledMap::tilesetOf(u32 gid) const noexcept {
    const auto it =
        std::ranges::find_if(tilesets, [gid](const TiledTileset& tileset) { return tileset.contains(gid); });
    return it != tilesets.end() ? &*it : nullptr;
}

const TiledTileLayer* TiledMap::findTileLayer(std::string_view name) const noexcept {
    const auto it = std::ranges::find(tileLayers, name, &TiledTileLayer::name);
    return it != tileLayers.end() ? &*it : nullptr;
}

const TiledImageLayer* TiledMap::findImageLayer(std::string_view name) const noexcept {
    const auto it = std::ranges::find(imageLayers, name, &TiledImageLayer::name);
    return it != imageLayers.end() ? &*it : nullptr;
}

const TiledObjectLayer* TiledMap::findObjectLayer(std::string_view name) const noexcept {
    const auto it = std::ranges::find(objectLayers, name, &TiledObjectLayer::name);
    return it != objectLayers.end() ? &*it : nullptr;
}

Result<TiledMap> parseTiledMap(std::span<const std::byte> bytes, std::string_view mapPath,
                               const TiledFileReader& readFile) {
    TESERRA_TRY_ASSIGN(const JsonDocument document, JsonDocument::parse(bytes));
    return readMap(document.root(), mapPath, readFile);
}

Result<TiledMap> TiledMapLoader::load(AssetLoadContext& context, std::span<const std::byte> bytes) {
    return parseTiledMap(bytes, context.path(),
                         [&](std::string_view virtualPath) { return context.readFile(virtualPath); });
}

} // namespace teserra::assets
