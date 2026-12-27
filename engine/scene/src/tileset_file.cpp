#include <teserra/scene/tileset_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/assert.hpp>

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <utility>

namespace teserra::scene {

namespace {

constexpr std::array<std::string_view, 3> kKindNames{"edges", "blob", "corners"};

Unexpected invalidTileset(std::string_view message) {
    return Unexpected(
        Error{.code = ErrorCode::InvalidData, .module = Module::Scene, .message = std::string(message)});
}

// A pair of whole numbers [x, y] from 0, or `fallback` when the key is missing.
Result<UVec2> readPair(assets::JsonValue object, std::string_view key, std::optional<UVec2> fallback) {
    const assets::JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return *fallback;
    }
    std::array<i64, 2> numbers{-1, -1};
    if (value.isArray() && value.size() == 2) {
        usize index = 0;
        value.forEach([&](assets::JsonValue element) { numbers[index++] = element.asInt().value_or(-1); });
    }
    constexpr i64 kMax = i64{1} << 20;
    if (numbers[0] < 0 || numbers[1] < 0 || numbers[0] > kMax || numbers[1] > kMax) {
        return invalidTileset(std::format("'{}' must be two whole numbers from 0", key));
    }
    return UVec2{static_cast<u32>(numbers[0]), static_cast<u32>(numbers[1])};
}

// The value of the name `name` in `names`.
template <typename E, usize N>
std::optional<E> fromName(const std::array<std::string_view, N>& names, std::string_view name) noexcept {
    const auto found = std::ranges::find(names, name);
    return found == names.end() ? std::nullopt : std::optional<E>(static_cast<E>(found - names.begin()));
}

// The largest tile id: what a TileId holds without its flip flags.
constexpr auto kLargestTileId = static_cast<i64>(TileId{~kTileFlagMask});

// A tile id from 1 to kLargestTileId.
std::optional<TileId> readTileId(assets::JsonValue value, bool zeroAllowed) {
    const std::optional<i64> id = value.asInt();
    if (!id || *id < (zeroAllowed ? 0 : 1) || *id > kLargestTileId) {
        return std::nullopt;
    }
    return static_cast<TileId>(*id);
}

Result<void> readTile(assets::JsonValue item, TilesetDef& def) {
    const std::optional<TileId> id = readTileId(item["id"], false);
    if (!id) {
        return invalidTileset("A tile needs an 'id' from 1");
    }
    const std::string where = std::format("tile {}: ", *id);
    if (*id <= def.tiles.size() && def.tiles[*id - 1] != TileProperties{}) {
        return invalidTileset(std::format("{}listed twice", where));
    }
    TileProperties properties;
    if (item["solid"].exists()) {
        const std::optional<bool> solid = item["solid"].asBool();
        if (!solid) {
            return invalidTileset(std::format("{}'solid' must be true or false", where));
        }
        properties.solid = *solid;
    }
    if (item["oneWay"].exists()) {
        const std::optional<bool> oneWay = item["oneWay"].asBool();
        if (!oneWay) {
            return invalidTileset(std::format("{}'oneWay' must be true or false", where));
        }
        properties.oneWay = *oneWay;
    }
    if (item["shape"].exists()) {
        const std::optional<TileShape> shape =
            tileShapeNamed(item["shape"].asString().value_or(std::string_view{}));
        if (!shape) {
            return invalidTileset(
                std::format("{}'shape' is not the name of a tile shape, such as \"slope\"", where));
        }
        properties.shape = *shape;
    }
    if (item["animation"].exists()) {
        if (!item["animation"].isArray()) {
            return invalidTileset(std::format("{}'animation' must be a list of frames", where));
        }
        Result<void> result;
        item["animation"].forEach([&](assets::JsonValue frame) {
            const std::optional<TileId> tile = readTileId(frame["tile"], false);
            const std::optional<f64> seconds = frame["seconds"].asNumber();
            if (!tile || !seconds || !(*seconds > 0.0)) {
                result = invalidTileset(
                    std::format("{}a frame needs a 'tile' from 1 and 'seconds' above 0", where));
                return false;
            }
            properties.animation.push_back({.tile = *tile, .seconds = static_cast<f32>(*seconds)});
            return true;
        });
        TESERRA_TRY(result);
    }
    def.properties(*id) = std::move(properties);
    return {};
}

Result<void> readTerrain(assets::JsonValue item, TilesetDef& def) {
    const std::string where = std::format("terrain {}: ", def.terrains.size());
    const std::optional<std::string_view> name = item["name"].asString();
    if (!name || name->empty()) {
        return invalidTileset(std::format("{}needs a 'name'", where));
    }
    const std::optional<TerrainKind> kind =
        fromName<TerrainKind>(kKindNames, item["kind"].asString().value_or(std::string_view{}));
    if (!kind) {
        return invalidTileset(std::format("{}'kind' is not one of edges, blob, corners", where));
    }
    TerrainDef terrain = TerrainDef::empty(std::string(*name), *kind);
    const assets::JsonValue tiles = item["tiles"];
    if (!tiles.isArray() || tiles.size() != terrain.tiles.size()) {
        return invalidTileset(
            std::format("{}'tiles' must list {} tile ids (0 for none)", where, terrain.tiles.size()));
    }
    usize index = 0;
    Result<void> result;
    tiles.forEach([&](assets::JsonValue tile) {
        const std::optional<TileId> id = readTileId(tile, true);
        if (!id) {
            result = invalidTileset(std::format("{}tile {} is not a tile id", where, index));
            return false;
        }
        terrain.tiles[index++] = *id;
        return true;
    });
    TESERRA_TRY(result);
    def.terrains.push_back(std::move(terrain));
    return {};
}

} // namespace

TerrainDef TerrainDef::empty(std::string name, TerrainKind kind) {
    return TerrainDef{
        .name = std::move(name), .kind = kind, .tiles = std::vector<TileId>(terrainTileCount(kind))};
}

std::optional<u8> TerrainDef::maskOf(TileId tile) const noexcept {
    const auto found = std::ranges::find(tiles, tile);
    if (tile == kNoTile || found == tiles.end()) {
        return std::nullopt;
    }
    return terrainSlotMask(kind, static_cast<usize>(found - tiles.begin()));
}

void TerrainDef::assign(TileId tile, u8 neighbors) {
    remove(tile);
    tiles[terrainSlot(kind, neighbors)] = tile;
}

void TerrainDef::remove(TileId tile) noexcept {
    if (tile == kNoTile) {
        return;
    }
    std::ranges::replace(tiles, tile, kNoTile);
}

const TileProperties& TilesetDef::properties(TileId tile) const noexcept {
    static const TileProperties kDefaults{};
    return tile >= 1 && tile <= tiles.size() ? tiles[tile - 1] : kDefaults;
}

TileProperties& TilesetDef::properties(TileId tile) {
    TESERRA_ASSERT(tile >= 1, "Tile ids count from 1");
    if (tiles.size() < tile) {
        tiles.resize(tile);
    }
    return tiles[tile - 1];
}

std::string_view terrainKindName(TerrainKind kind) noexcept {
    const auto index = static_cast<usize>(kind);
    return index < kKindNames.size() ? kKindNames[index] : kKindNames[0];
}

Result<TilesetDef> parseTilesetDef(std::string_view json) {
    Result<assets::JsonDocument> document = assets::JsonDocument::parse(json);
    if (!document) {
        return invalidTileset(std::format("A tileset file is JSON: {}", document.error().message));
    }
    const assets::JsonValue root = document->root();
    if (!root.isObject()) {
        return invalidTileset("A tileset file holds an object");
    }
    if (root["version"].asInt() != kTilesetFileVersion) {
        return invalidTileset(
            std::format("A tileset file of version {} is read, not another", kTilesetFileVersion));
    }
    TilesetDef def;
    const std::optional<std::string_view> texture = root["texture"].asString();
    if (!texture || texture->empty()) {
        return invalidTileset("A tileset file names its 'texture'");
    }
    def.texture = std::string(*texture);
    const assets::JsonValue grid = root["grid"];
    if (!grid.isObject()) {
        return invalidTileset("A tileset file has a 'grid' with its 'cellSize'");
    }
    TESERRA_TRY_ASSIGN(def.cellSize, readPair(grid, "cellSize", std::nullopt));
    if (def.cellSize.x == 0U || def.cellSize.y == 0U) {
        return invalidTileset("'cellSize' must not be zero");
    }
    TESERRA_TRY_ASSIGN(def.margin, readPair(grid, "margin", UVec2{0U}));
    TESERRA_TRY_ASSIGN(def.spacing, readPair(grid, "spacing", UVec2{0U}));
    if (root["pixelsPerUnit"].exists()) {
        const std::optional<f64> pixels = root["pixelsPerUnit"].asNumber();
        if (!pixels || !(*pixels > 0.0) || *pixels > static_cast<f64>(std::numeric_limits<f32>::max())) {
            return invalidTileset("'pixelsPerUnit' must be a number above 0");
        }
        def.pixelsPerUnit = static_cast<f32>(*pixels);
    }
    Result<void> result;
    if (root["tiles"].exists()) {
        if (!root["tiles"].isArray()) {
            return invalidTileset("'tiles' must be a list");
        }
        root["tiles"].forEach([&](assets::JsonValue item) {
            result = readTile(item, def);
            return result.has_value();
        });
        TESERRA_TRY(result);
    }
    if (root["terrains"].exists()) {
        if (!root["terrains"].isArray()) {
            return invalidTileset("'terrains' must be a list");
        }
        root["terrains"].forEach([&](assets::JsonValue item) {
            result = readTerrain(item, def);
            return result.has_value();
        });
        TESERRA_TRY(result);
    }
    return def;
}

std::string writeTilesetDef(const TilesetDef& def) {
    using Layout = assets::JsonWriter::Layout;
    assets::JsonWriter json(2);
    const auto pair = [&](std::string_view key, UVec2 value) {
        json.key(key).beginArray().integer(value.x).integer(value.y).endArray();
    };
    json.beginObject();
    json.key("version").integer(kTilesetFileVersion);
    json.key("texture").string(def.texture);
    json.key("grid").beginObject(Layout::Inline);
    pair("cellSize", def.cellSize);
    if (def.margin != UVec2{0U}) {
        pair("margin", def.margin);
    }
    if (def.spacing != UVec2{0U}) {
        pair("spacing", def.spacing);
    }
    json.endObject();
    if (def.pixelsPerUnit != renderer::kDefaultPixelsPerUnit) {
        json.key("pixelsPerUnit").number(def.pixelsPerUnit);
    }
    json.key("tiles").beginArray(Layout::Expanded);
    for (usize index = 0; index < def.tiles.size(); ++index) {
        const TileProperties& tile = def.tiles[index];
        if (tile == TileProperties{}) {
            continue;
        }
        json.beginObject(Layout::Inline).key("id").integer(static_cast<i64>(index + 1));
        if (tile.solid) {
            json.key("solid").boolean(true);
        }
        if (tile.shape != TileShape::Full) {
            json.key("shape").string(tileShapeName(tile.shape));
        }
        if (tile.oneWay) {
            json.key("oneWay").boolean(true);
        }
        if (!tile.animation.empty()) {
            json.key("animation").beginArray();
            for (const TileFrame& frame : tile.animation) {
                json.beginObject(Layout::Inline)
                    .key("tile")
                    .integer(frame.tile)
                    .key("seconds")
                    .number(frame.seconds)
                    .endObject();
            }
            json.endArray();
        }
        json.endObject();
    }
    json.endArray();
    json.key("terrains").beginArray(Layout::Expanded);
    for (const TerrainDef& terrain : def.terrains) {
        json.beginObject(Layout::Expanded)
            .key("name")
            .string(terrain.name)
            .key("kind")
            .string(terrainKindName(terrain.kind));
        json.key("tiles").beginArray();
        for (const TileId tile : terrain.tiles) {
            json.integer(tile);
        }
        json.endArray().endObject();
    }
    json.endArray();
    json.endObject();
    return json.text() + "\n";
}

Result<Tileset> buildTileset(const TilesetDef& def, assets::Asset<renderer::Texture> texture) {
    const renderer::SpriteGrid grid{.cellSize = def.cellSize, .margin = def.margin, .spacing = def.spacing};
    std::vector<TileProperties> properties = def.tiles;
    Result<Tileset> tileset = [&]() -> Result<Tileset> {
        TESERRA_TRY_ASSIGN(renderer::SpriteSheet sheet,
                           renderer::SpriteSheet::grid(std::move(texture), grid, def.pixelsPerUnit));
        if (sheet.regions().empty()) {
            return fail(ErrorCode::InvalidArgument, Module::Scene, "no whole cell of {} x {} texels fits",
                        def.cellSize.x, def.cellSize.y);
        }
        // Properties past the last tile are dropped: a texture cut smaller keeps the file readable.
        if (properties.size() > sheet.regions().size()) {
            properties.resize(sheet.regions().size());
        }
        return Tileset(std::move(sheet), std::move(properties));
    }();
    if (!tileset) {
        return invalidTileset(std::format("The grid does not fit the texture: {}", tileset.error().message));
    }
    std::vector<Terrain> terrains;
    std::vector<std::string> names;
    for (const TerrainDef& terrain : def.terrains) {
        terrains.push_back(makeTerrain(terrain.kind, terrain.tiles));
        names.push_back(terrain.name);
    }
    tileset->setTerrains(std::move(terrains), std::move(names));
    return tileset;
}

Result<assets::PreparedAsset> TilesetLoader::prepare(const assets::AssetPrepareContext& context,
                                                     std::span<const std::byte> bytes) const {
    // Only the texture's path: load() reports what is wrong with a file.
    if (const Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes)) {
        if (const std::optional<std::string_view> path = document->root()["texture"].asString()) {
            if (const Result<std::string> resolved = assets::resolveRelativePath(context.path(), *path)) {
                context.dependsOn<renderer::Texture>(*resolved);
            }
        }
    }
    return assets::PreparedAsset{};
}

Result<Tileset> TilesetLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    TESERRA_TRY_ASSIGN(const TilesetDef def,
                       parseTilesetDef(std::string_view(reinterpret_cast<const char*>(bytes.data()), // NOLINT
                                                        bytes.size())));
    TESERRA_TRY_ASSIGN(const std::string texture, assets::resolveRelativePath(context.path(), def.texture));
    return buildTileset(def, context.load<renderer::Texture>(texture));
}

Result<void> TilesetLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                   Tileset& asset) {
    Result<Tileset> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

} // namespace teserra::scene
