#include <teserra/assets/tiled.hpp>

#include <teserra/assets/json.hpp>

#include "inflate.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace teserra::assets {

namespace {

// Bit 28 of a gid is the rotation of hexagonal maps, which is not supported (the other flags are).
constexpr u32 kGidHexRotationBit = 0x10000000U;

// Groups in groups deeper than this are taken for broken data, so the layers are not read without end.
constexpr usize kMaxGroupDepth = 64;

Error invalid(std::string_view context, std::string_view message) {
    return Error{.code = ErrorCode::InvalidData,
                 .module = Module::Assets,
                 .message = std::format("{}: {}", context, message)};
}

Error unsupported(std::string_view context, std::string_view message) {
    return Error{.code = ErrorCode::Unsupported,
                 .module = Module::Assets,
                 .message = std::format("{}: {}", context, message)};
}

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

// An integer member in [min, max]; `fallback` when it is missing and optional.
Result<i64> readInt(JsonValue object, std::string_view key, std::string_view context, i64 min, i64 max,
                    std::optional<i64> fallback = std::nullopt) {
    const JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return *fallback;
    }
    const std::optional<i64> number = value.asInt();
    if (!number) {
        return Unexpected(
            invalid(context, std::format("'{}' must be an integer, not {}", key, value.typeName())));
    }
    if (*number < min || *number > max) {
        return Unexpected(
            invalid(context, std::format("'{}' is {}, outside [{}, {}]", key, *number, min, max)));
    }
    return *number;
}

Result<u32> readCount(JsonValue object, std::string_view key, std::string_view context, i64 min,
                      std::optional<i64> fallback = std::nullopt) {
    TESERRA_TRY_ASSIGN(const i64 value,
                       readInt(object, key, context, min, std::numeric_limits<i32>::max(), fallback));
    return static_cast<u32>(value);
}

Result<f32> readNumber(JsonValue object, std::string_view key, std::string_view context, f32 fallback) {
    const JsonValue value = object[key];
    if (!value.exists()) {
        return fallback;
    }
    const std::optional<f64> number = value.asNumber();
    if (!number) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a number, not {}", key, value.typeName())));
    }
    return static_cast<f32>(*number);
}

Result<std::string> readString(JsonValue object, std::string_view key, std::string_view context,
                               std::optional<std::string_view> fallback = std::nullopt) {
    const JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return std::string(*fallback);
    }
    const std::optional<std::string_view> text = value.asString();
    if (!text) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a string, not {}", key, value.typeName())));
    }
    return std::string(*text);
}

Result<bool> readBool(JsonValue object, std::string_view key, std::string_view context, bool fallback) {
    const JsonValue value = object[key];
    if (!value.exists()) {
        return fallback;
    }
    const std::optional<bool> flag = value.asBool();
    if (!flag) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a boolean, not {}", key, value.typeName())));
    }
    return *flag;
}

// Visits the elements of an optional array member, stopping at the first error.
template <typename F>
Result<void> forEachIn(JsonValue object, std::string_view key, std::string_view context, F&& visit) {
    const JsonValue array = object[key];
    if (!array.exists()) {
        return {};
    }
    if (!array.isArray()) {
        return Unexpected(
            invalid(context, std::format("'{}' must be an array, not {}", key, array.typeName())));
    }
    Result<void> result;
    array.forEach([&](JsonValue element) {
        result = visit(element);
        return result.has_value();
    });
    return result;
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
        if (!properties.items.empty() || !animation.empty()) {
            tileset.tiles.push_back(
                {.id = id, .properties = std::move(properties), .animation = std::move(animation)});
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
    TESERRA_TRY(readTilesetFields(document->root(), path, fileContext, tileset));
    return tileset;
}

// The most that a deflate stream can grow when decoded: a match of 258 bytes takes at least two bits.
constexpr usize kMaxDeflateRatio = 1032;

// The value of a base64 digit (RFC 4648, the standard alphabet); -1 for any other character.
constexpr std::array<i8, 256> kBase64Digits = [] {
    std::array<i8, 256> digits{};
    digits.fill(-1);
    constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (usize i = 0; i < kAlphabet.size(); ++i) {
        digits[static_cast<u8>(kAlphabet[i])] = static_cast<i8>(i);
    }
    return digits;
}();

// The bytes of base64 `text`, padded with '=' to a multiple of four characters as Tiled writes it;
// std::nullopt for any other text.
std::optional<std::vector<std::byte>> decodeBase64(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    const usize padding = text.ends_with("==") ? 2 : (text.ends_with('=') ? 1 : 0);
    std::vector<std::byte> bytes;
    bytes.reserve((text.size() / 4 * 3) - padding);
    for (usize at = 0; at < text.size(); at += 4) {
        const bool last = at + 4 == text.size();
        u32 group = 0;
        for (usize i = 0; i < 4; ++i) {
            const char character = text[at + i];
            const bool padded = last && i >= 4 - padding;
            const i8 digit = kBase64Digits[static_cast<u8>(character)];
            if (!padded && digit < 0) {
                return std::nullopt;
            }
            group = (group << 6U) | (padded ? 0U : static_cast<u32>(digit));
        }
        const usize groupBytes = last ? 3 - padding : 3;
        for (usize i = 0; i < groupBytes; ++i) {
            bytes.push_back(static_cast<std::byte>((group >> (16U - (8U * i))) & 0xFFU));
        }
    }
    return bytes;
}

// The gids of a tile layer's data, `size.x` by `size.y`: a CSV array of numbers, or base64 text of
// little-endian 32-bit gids, compressed with zlib or gzip or not at all.
Result<std::vector<u32>> readLayerData(JsonValue object, UVec2 size, std::string_view context) {
    const usize count = static_cast<usize>(size.x) * size.y;
    TESERRA_TRY_ASSIGN(const std::string encoding, readString(object, "encoding", context, "csv"));
    TESERRA_TRY_ASSIGN(const std::string compression, readString(object, "compression", context, ""));
    const JsonValue data = object["data"];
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

// A layer's "tintcolor", "#RRGGBB" or "#AARRGGBB" in sRGB, as a linear Color; white if it has none.
Result<Color> readTint(JsonValue object, std::string_view context) {
    constexpr std::string_view kKey = "tintcolor";
    if (!object[kKey].exists()) {
        return Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    }
    TESERRA_TRY_ASSIGN(const std::string text, readString(object, kKey, context));
    const std::string_view digits = std::string_view(text).substr(text.starts_with('#') ? 1 : 0);
    u32 value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
    if ((digits.size() != 6 && digits.size() != 8) || error != std::errc{} ||
        end != digits.data() + digits.size()) {
        return Unexpected(
            invalid(context, std::format("'{}' is '{}', not a color like #RRGGBB or #AARRGGBB", kKey, text)));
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
    TESERRA_TRY_ASSIGN(own.tint, readTint(object, context));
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

Result<TiledTileLayer> readTileLayer(JsonValue object, const TiledMap& map, std::string_view mapPath,
                                     const LayerFields* group) {
    TiledTileLayer layer;
    TESERRA_TRY_ASSIGN(LayerFields fields, readLayerFields(object, "a tile layer", group));
    const std::string context = takeFields(std::move(fields), layer);
    TESERRA_TRY_ASSIGN(layer.size.x, readCount(object, "width", context, 1));
    TESERRA_TRY_ASSIGN(layer.size.y, readCount(object, "height", context, 1));
    TESERRA_TRY_ASSIGN(layer.properties, readProperties(object, context, mapPath));

    TESERRA_TRY_ASSIGN(layer.gids, readLayerData(object, layer.size, context));
    for (usize i = 0; i < layer.gids.size(); ++i) {
        const auto column = static_cast<u32>(i % layer.size.x);
        const auto row = static_cast<u32>(i / layer.size.x);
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

// The shape of an object and what only that shape has: its points or its tile.
Result<void> readShape(JsonValue item, const TiledMap& map, std::string_view where, TiledObject& result) {
    if (item["template"].exists()) {
        return Unexpected(unsupported(
            where,
            "objects from templates are not supported; detach the template in Tiled (Detach Template)"));
    }
    if (item["text"].exists()) {
        return Unexpected(unsupported(where, "text objects are not supported"));
    }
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
        TESERRA_TRY(checkGid(map, result.gid, where, "its tile"));
        if ((result.gid & kTiledGidIndexMask) == 0) {
            return Unexpected(invalid(where, "a tile object needs a tile"));
        }
    }
    return {};
}

Result<TiledObjectLayer> readObjectLayer(JsonValue object, const TiledMap& map, std::string_view mapPath,
                                         const LayerFields* group) {
    TiledObjectLayer layer;
    TESERRA_TRY_ASSIGN(LayerFields fields, readLayerFields(object, "an object layer", group));
    const std::string context = takeFields(std::move(fields), layer);
    TESERRA_TRY_ASSIGN(layer.properties, readProperties(object, context, mapPath));
    const Result<void> visited = forEachIn(object, "objects", context, [&](JsonValue item) -> Result<void> {
        TiledObject result;
        TESERRA_TRY_ASSIGN(result.id, readCount(item, "id", context, 0, 0));
        TESERRA_TRY_ASSIGN(result.name, readString(item, "name", context, ""));
        const std::string where = std::format("{}: object {} '{}'", context, result.id, result.name);
        TESERRA_TRY(readShape(item, map, where, result));
        // Tiled 1.9 renamed "type" to "class".
        TESERRA_TRY_ASSIGN(result.type,
                           readString(item, item["class"].exists() ? "class" : "type", where, ""));
        TESERRA_TRY_ASSIGN(result.position.x, readNumber(item, "x", where, 0.0F));
        TESERRA_TRY_ASSIGN(result.position.y, readNumber(item, "y", where, 0.0F));
        TESERRA_TRY_ASSIGN(result.size.x, readNumber(item, "width", where, 0.0F));
        TESERRA_TRY_ASSIGN(result.size.y, readNumber(item, "height", where, 0.0F));
        TESERRA_TRY_ASSIGN(result.rotation, readNumber(item, "rotation", where, 0.0F));
        TESERRA_TRY_ASSIGN(result.visible, readBool(item, "visible", where, true));
        TESERRA_TRY_ASSIGN(result.properties, readProperties(item, where, mapPath));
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
Result<void> readLayers(JsonValue parent, std::string_view context, TiledMap& map, std::string_view mapPath,
                        const LayerFields* group, usize depth) {
    return forEachIn(parent, "layers", context, [&](JsonValue layer) -> Result<void> {
        TESERRA_TRY_ASSIGN(const std::string type, readString(layer, "type", "a layer"));
        // Groups are flattened, so the layers read so far are the ones below this one.
        const auto order =
            static_cast<u32>(map.tileLayers.size() + map.objectLayers.size() + map.imageLayers.size());
        if (type == "tilelayer") {
            TESERRA_TRY_ASSIGN(TiledTileLayer tiles, readTileLayer(layer, map, mapPath, group));
            tiles.order = order;
            map.tileLayers.push_back(std::move(tiles));
            return {};
        }
        if (type == "objectgroup") {
            TESERRA_TRY_ASSIGN(TiledObjectLayer objects, readObjectLayer(layer, map, mapPath, group));
            objects.order = order;
            map.objectLayers.push_back(std::move(objects));
            return {};
        }
        if (type == "imagelayer") {
            TESERRA_TRY_ASSIGN(TiledImageLayer image, readImageLayer(layer, mapPath, group));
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
        return readLayers(layer, where, map, mapPath, &fields, depth + 1);
    });
}

Result<TiledMap> readMap(JsonValue root, std::string_view mapPath, const TiledFileReader& readFile) {
    constexpr std::string_view kMap = "map";
    if (!root.isObject()) {
        return Unexpected(invalid(kMap, std::format("the file holds {}, not an object", root.typeName())));
    }
    TESERRA_TRY_ASSIGN(const std::string orientation, readString(root, "orientation", kMap, "orthogonal"));
    if (orientation != "orthogonal") {
        return Unexpected(
            unsupported(kMap, std::format("{} maps are not supported, only orthogonal ones", orientation)));
    }
    TESERRA_TRY_ASSIGN(const bool infinite, readBool(root, "infinite", kMap, false));
    if (infinite) {
        return Unexpected(
            unsupported(kMap, "infinite maps are not supported; turn off 'Infinite' in the map properties"));
    }

    TiledMap map;
    TESERRA_TRY_ASSIGN(map.size.x, readCount(root, "width", kMap, 1));
    TESERRA_TRY_ASSIGN(map.size.y, readCount(root, "height", kMap, 1));
    TESERRA_TRY_ASSIGN(map.tileSize.x, readCount(root, "tilewidth", kMap, 1));
    TESERRA_TRY_ASSIGN(map.tileSize.y, readCount(root, "tileheight", kMap, 1));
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

    TESERRA_TRY(readLayers(root, kMap, map, mapPath, nullptr, 0));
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
