// Tiled maps: a map saved by Tiled 1.10 (JSON, CSV layer data) with an external and an embedded tileset,
// custom properties and objects of every shape loads with the right tiles and properties; unsupported
// features and broken data fail with errors that name the layer and the tile or object.

#include <teserra/assets/tiled.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

// As Tiled 1.10 saves a 4x3 map with an external tileset (terrain.tsj, gids 1-8) and an embedded one
// (gids 9-10).
constexpr std::string_view kLevel = R"({ "compressionlevel":-1,
 "height":3,
 "infinite":false,
 "layers":[
        {
         "data":[1, 1, 2, 2,
            1, 3, 3, 2,
            4, 4, 4, 4],
         "height":3,
         "id":1,
         "name":"ground",
         "opacity":1,
         "type":"tilelayer",
         "visible":true,
         "width":4,
         "x":0,
         "y":0
        },
        {
         "data":[0, 0, 9, 0,
            0, 0, 0, 0,
            0, 10, 0, 0],
         "height":3,
         "id":2,
         "name":"decor",
         "opacity":0.5,
         "properties":[
                {
                 "name":"parallax",
                 "type":"float",
                 "value":0.25
                }],
         "type":"tilelayer",
         "visible":false,
         "width":4,
         "x":0,
         "y":0
        },
        {
         "draworder":"topdown",
         "id":3,
         "name":"spawns",
         "objects":[
                {
                 "class":"spawn",
                 "height":16,
                 "id":1,
                 "name":"player",
                 "properties":[
                        {
                         "name":"facing",
                         "type":"string",
                         "value":"left"
                        }],
                 "rotation":0,
                 "visible":true,
                 "width":8,
                 "x":20,
                 "y":12.5
                }],
         "opacity":1,
         "type":"objectgroup",
         "visible":true,
         "x":0,
         "y":0
        }],
 "nextlayerid":4,
 "nextobjectid":2,
 "orientation":"orthogonal",
 "properties":[
        {
         "name":"music",
         "type":"file",
         "value":"..\/audio\/theme.ogg"
        },
        {
         "name":"night",
         "type":"bool",
         "value":true
        },
        {
         "name":"spawnCount",
         "type":"int",
         "value":3
        },
        {
         "name":"tint",
         "type":"color",
         "value":"#ff336699"
        }],
 "renderorder":"right-down",
 "tiledversion":"1.10.2",
 "tileheight":16,
 "tilesets":[
        {
         "firstgid":1,
         "source":"..\/tiles\/terrain.tsj"
        },
        {
         "columns":2,
         "firstgid":9,
         "image":"props.png",
         "imageheight":16,
         "imagewidth":32,
         "margin":0,
         "name":"props",
         "spacing":0,
         "tilecount":2,
         "tileheight":16,
         "tilewidth":16
        }],
 "tilewidth":16,
 "type":"map",
 "version":"1.10",
 "width":4
})";

constexpr std::string_view kTerrain = R"({ "columns":4,
 "image":"terrain.png",
 "imageheight":34,
 "imagewidth":70,
 "margin":1,
 "name":"terrain",
 "spacing":2,
 "tilecount":8,
 "tiledversion":"1.10.2",
 "tileheight":16,
 "tiles":[
        {
         "id":3,
         "properties":[
                {
                 "name":"solid",
                 "type":"bool",
                 "value":true
                }]
        }],
 "tilewidth":16,
 "type":"tileset",
 "version":"1.10"
})";

std::vector<std::byte> bytesOf(std::string_view text) {
    const auto* first = reinterpret_cast<const std::byte*>(text.data());
    return {first, first + text.size()};
}

// Reads files from a map of virtual paths, and counts the reads of each.
struct Files {
    std::map<std::string, std::string, std::less<>> byPath{
        {"assets://tiles/terrain.tsj", std::string(kTerrain)}};
    std::map<std::string, usize, std::less<>> reads{};

    TiledFileReader reader() {
        return [this](std::string_view path) -> Result<std::vector<std::byte>> {
            ++reads[std::string(path)];
            const auto it = byPath.find(path);
            if (it == byPath.end()) {
                return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
            }
            return bytesOf(it->second);
        };
    }
};

Result<TiledMap> parse(std::string_view text, Files& files) {
    return parseTiledMap(bytesOf(text), "assets://maps/level.tmj", files.reader());
}

// kLevel with `from` replaced by `to`, which must occur in it.
std::string edited(std::string_view from, std::string_view to) {
    std::string text(kLevel);
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

// kLevel with the data of the layer 'ground' replaced by `data`: its members "data", "encoding" and
// "compression".
std::string groundData(std::string_view data) {
    return edited("\"data\":[1, 1, 2, 2,\n            1, 3, 3, 2,\n            4, 4, 4, 4]", data);
}

Error parseError(std::string_view text) {
    Files files;
    const Result<TiledMap> map = parse(text, files);
    REQUIRE_FALSE(map.has_value());
    return map.error();
}

} // namespace

TEST_CASE("Tiled: a map saved by Tiled loads with its tiles, tilesets, objects and properties",
          "[assets][tiled]") {
    Files files;
    const Result<TiledMap> loaded = parse(kLevel, files);
    REQUIRE(loaded.has_value());
    const TiledMap& map = loaded.value();
    CHECK(map.size == UVec2{4, 3});
    CHECK(map.tileSize == UVec2{16, 16});
    CHECK_FALSE(map.infinite);

    REQUIRE(map.tilesets.size() == 2);
    const TiledTileset& terrain = map.tilesets[0];
    CHECK(terrain.name == "terrain");
    CHECK(terrain.firstGid == 1);
    CHECK(terrain.image == "assets://tiles/terrain.png"); // relative to the .tsj
    CHECK(terrain.imageSize == UVec2{70, 34});
    CHECK(terrain.margin == 1);
    CHECK(terrain.spacing == 2);
    CHECK(terrain.columns == 4);
    CHECK(terrain.tileCount == 8);
    REQUIRE(terrain.tileProperties(3) != nullptr);
    CHECK(terrain.tileProperties(3)->getBool("solid") == true);
    CHECK(terrain.tileProperties(0) == nullptr);
    const TiledTileset& props = map.tilesets[1];
    CHECK(props.image == "assets://maps/props.png"); // relative to the map
    CHECK(props.firstGid == 9);
    CHECK(map.tilesetOf(4) == &terrain);
    CHECK(map.tilesetOf(10) == &props);
    CHECK(map.tilesetOf(0) == nullptr);
    CHECK(map.tilesetOf(11) == nullptr);

    REQUIRE(map.tileLayers.size() == 2);
    const TiledTileLayer& ground = map.tileLayers[0];
    CHECK(ground.name == "ground");
    CHECK(ground.size == UVec2{4, 3});
    CHECK(ground.gids == std::vector<u32>{1, 1, 2, 2, 1, 3, 3, 2, 4, 4, 4, 4});
    CHECK(ground.gid(1, 1) == 3); // column 1 of the middle row
    CHECK(ground.visible);
    const TiledTileLayer* decor = map.findTileLayer("decor");
    REQUIRE(decor != nullptr);
    CHECK_FALSE(decor->visible);
    CHECK(decor->opacity == 0.5F);
    CHECK(decor->properties.getNumber("parallax") == 0.25); // a custom property, not the parallax factor
    CHECK(decor->parallax == Vec2{1.0F});
    CHECK(decor->tint == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    CHECK(map.imageLayers.empty());
    CHECK(map.parallaxOrigin == Vec2{0.0F});
    CHECK(decor->gid(2, 0) == 9);

    const TiledObjectLayer* spawns = map.findObjectLayer("spawns");
    REQUIRE(spawns != nullptr);
    REQUIRE(spawns->objects.size() == 1);
    const TiledObject& player = spawns->objects[0];
    CHECK(player.id == 1);
    CHECK(player.name == "player");
    CHECK(player.type == "spawn");
    CHECK(player.position == Vec2{20.0F, 12.5F});
    CHECK(player.size == Vec2{8.0F, 16.0F});
    CHECK(player.properties.getString("facing") == "left");

    CHECK(map.properties.getString("music") == "assets://audio/theme.ogg");
    CHECK(map.properties.getBool("night") == true);
    CHECK(map.properties.getInt("spawnCount") == 3);
    CHECK(map.properties.getNumber("spawnCount") == 3.0);
    CHECK(map.properties.getString("tint") == "#ff336699");
    CHECK_FALSE(map.properties.getBool("music").has_value()); // a string, not a bool
    CHECK(map.properties.find("missing") == nullptr);
}

TEST_CASE("Tiled: the loader reads the map and its tileset through the mount points", "[assets][tiled]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/assets/maps/level.tmj", kLevel);
    files.addTextFile("/game/assets/tiles/terrain.tsj", kTerrain);
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    AssetRegistry registry{{.mounts = &mounts}};
    registry.registerLoader<TiledMap>(std::make_unique<TiledMapLoader>());

    const Asset<TiledMap> level = registry.load<TiledMap>("assets://maps/level.tmj");
    REQUIRE(level.isLoaded());
    CHECK(level.get().tilesets[0].tileCount == 8);
    CHECK(level.get().tileLayers.size() == 2);
}

TEST_CASE("Tiled: unsupported features fail with errors that name them", "[assets][tiled]") {
    const auto unsupported = [](std::string_view text, std::string_view expected) {
        const Error error = parseError(text);
        CHECK(error.code == ErrorCode::Unsupported);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    unsupported(groundData(R"("encoding":"base64", "compression":"zstd", "data":"KLUv/SAA")"),
                "layer 'ground': zstd layer data is not supported");
    unsupported(edited("0, 10, 0, 0]", "0, 268435466, 0, 0]"), // 10 | the rotation of hexagonal maps
                "layer 'decor': tile (1, 2) has a hexagonal rotation");
    unsupported(edited(R"("rotation":0,)", R"("rotation":0, "template":"..\/templates\/spawn.tx",)"),
                "template 'assets://templates/spawn.tx': only JSON templates (.tj) are supported");
    unsupported(edited(R"("source":"..\/tiles\/terrain.tsj")", R"("source":"..\/tiles\/terrain.tsx")"),
                "only JSON tilesets (.tsj) are supported");
    unsupported(edited(R"("type":"bool")", R"("type":"class")"),
                "map: property 'night': properties of type 'class'");
}

TEST_CASE("Tiled: isometric, staggered and hexagonal maps keep their layout",
          "[assets][tiled][orientation]") {
    Files files;
    const Result<TiledMap> isometric =
        parse(edited(R"("orientation":"orthogonal")", R"("orientation":"isometric")"), files);
    REQUIRE(isometric.has_value());
    CHECK(isometric->orientation == TiledOrientation::Isometric);
    CHECK(isometric->hexSideLength == 0);

    const Result<TiledMap> staggered =
        parse(edited(R"("orientation":"orthogonal")", R"("orientation":"staggered", "staggeraxis":"x",
               "staggerindex":"even")"),
              files);
    REQUIRE(staggered.has_value());
    CHECK(staggered->orientation == TiledOrientation::Staggered);
    CHECK(staggered->staggerAxis == TiledStaggerAxis::X);
    CHECK(staggered->staggerIndex == TiledStaggerIndex::Even);

    const Result<TiledMap> hexagonal =
        parse(edited(R"("orientation":"orthogonal")", R"("orientation":"hexagonal", "hexsidelength":6,
               "staggeraxis":"y", "staggerindex":"odd")"),
              files);
    REQUIRE(hexagonal.has_value());
    CHECK(hexagonal->orientation == TiledOrientation::Hexagonal);
    CHECK(hexagonal->staggerAxis == TiledStaggerAxis::Y);
    CHECK(hexagonal->staggerIndex == TiledStaggerIndex::Odd);
    CHECK(hexagonal->hexSideLength == 6);

    // An orthogonal map has no stagger: Tiled writes none, and one that is there changes nothing.
    const Result<TiledMap> orthogonal = parse(
        edited(R"("orientation":"orthogonal")", R"("orientation":"orthogonal", "staggeraxis":"x")"), files);
    REQUIRE(orthogonal.has_value());
    CHECK(orthogonal->staggerAxis == TiledStaggerAxis::Y);
}

TEST_CASE("Tiled: a tileset's tile offset moves its art", "[assets][tiled][orientation]") {
    Files files;
    const Result<TiledMap> plain = parse(kLevel, files);
    REQUIRE(plain.has_value());
    CHECK(plain->tilesets[1].tileOffset == IVec2{0});

    const Result<TiledMap> moved =
        parse(edited(R"("name":"props",)", R"("name":"props", "tileoffset":{"x":-3, "y":5},)"), files);
    REQUIRE(moved.has_value());
    CHECK(moved->tilesets[1].tileOffset == IVec2{-3, 5});
}

TEST_CASE("Tiled: a broken orientation, stagger or tile offset names the member",
          "[assets][tiled][orientation]") {
    const auto invalid = [](std::string_view from, std::string_view to, std::string_view expected) {
        const Error error = parseError(edited(from, to));
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    constexpr std::string_view kOrthogonal = R"("orientation":"orthogonal")";
    invalid(kOrthogonal, R"("orientation":"oblique")",
            "'orientation' is 'oblique', not one of orthogonal, isometric, staggered, hexagonal");
    invalid(kOrthogonal, R"("orientation":"staggered", "staggeraxis":"z")",
            "'staggeraxis' is 'z', not one of y, x");
    invalid(kOrthogonal, R"("orientation":"hexagonal", "staggerindex":"third")",
            "'staggerindex' is 'third', not one of odd, even");
    invalid(kOrthogonal, R"("orientation":"hexagonal", "hexsidelength":16)",
            "'hexsidelength' is 16, and a hexagon's side must be shorter than the tile, 16 pixels");
    invalid(kOrthogonal, R"("orientation":"hexagonal", "hexsidelength":-1)", "'hexsidelength'");
    invalid(R"("name":"props",)", R"("name":"props", "tileoffset":[1, 2],)",
            "'tileoffset' must be an object, not array");
    invalid(R"("name":"props",)", R"("name":"props", "tileoffset":{"x":0.5, "y":0},)", "'x'");
}

TEST_CASE("Tiled: ellipses, points, polygons, polylines and tile objects keep their shapes",
          "[assets][tiled][objects]") {
    // Five more objects before the player, as Tiled saves them.
    const std::string text = edited(R"("objects":[)", R"("objects":[
        {"ellipse":true, "height":10, "id":2, "name":"pond", "rotation":0, "visible":true, "width":20,
         "x":4, "y":6},
        {"height":0, "id":3, "name":"exit", "point":true, "rotation":0, "visible":true, "width":0,
         "x":60, "y":40},
        {"height":0, "id":4, "name":"roof",
         "polygon":[{"x":0, "y":0}, {"x":16, "y":-8}, {"x":32, "y":0}],
         "rotation":0, "visible":true, "width":0, "x":8, "y":24},
        {"height":0, "id":5, "name":"patrol", "polyline":[{"x":0, "y":0}, {"x":40, "y":0}],
         "rotation":0, "visible":true, "width":0, "x":4, "y":44},
        {"gid":2147483658, "height":16, "id":6, "name":"chest", "rotation":90, "visible":true, "width":16,
         "x":32, "y":48},)");
    Files files;
    const Result<TiledMap> map = parse(text, files);
    REQUIRE(map.has_value());
    const TiledObjectLayer* spawns = map->findObjectLayer("spawns");
    REQUIRE(spawns != nullptr);
    REQUIRE(spawns->objects.size() == 6);

    const TiledObject& pond = spawns->objects[0];
    CHECK(pond.shape == TiledObjectShape::Ellipse);
    CHECK(pond.position == Vec2{4.0F, 6.0F});
    CHECK(pond.size == Vec2{20.0F, 10.0F});
    CHECK(pond.points.empty());
    CHECK(pond.gid == 0);

    const TiledObject& exit = spawns->objects[1];
    CHECK(exit.shape == TiledObjectShape::Point);
    CHECK(exit.position == Vec2{60.0F, 40.0F});
    CHECK(exit.size == Vec2{0.0F});

    const TiledObject& roof = spawns->objects[2];
    CHECK(roof.shape == TiledObjectShape::Polygon);
    CHECK(roof.points == std::vector<Vec2>{{0.0F, 0.0F}, {16.0F, -8.0F}, {32.0F, 0.0F}});

    const TiledObject& patrol = spawns->objects[3];
    CHECK(patrol.shape == TiledObjectShape::Polyline);
    CHECK(patrol.points == std::vector<Vec2>{{0.0F, 0.0F}, {40.0F, 0.0F}});

    const TiledObject& chest = spawns->objects[4];
    CHECK(chest.shape == TiledObjectShape::Tile);
    CHECK(chest.gid == (10U | kTiledGidFlipX)); // the props tileset's second tile, mirrored
    CHECK(map->tilesetOf(chest.gid) == &map->tilesets[1]);
    CHECK(chest.size == Vec2{16.0F, 16.0F});
    CHECK(chest.rotation == 90.0F);

    CHECK(spawns->objects[5].shape == TiledObjectShape::Rectangle); // the player
}

// ---- Layer data in base64 (#588) --------------------------------------------------------------------------

TEST_CASE("Tiled: base64 layer data, plain or compressed with zlib or gzip", "[assets][tiled][encoding]") {
    // The ground layer's gids (1, 1, 2, 2, 1, 3, 3, 2, 4, 4, 4, 4) as 32-bit little-endian numbers, written
    // as Tiled writes them; the gzip stream carries a file name in its header.
    const std::vector<u32> expected{1, 1, 2, 2, 1, 3, 3, 2, 4, 4, 4, 4};
    const std::string data = GENERATE(
        std::string(
            R"("encoding":"base64", "data":"AQAAAAEAAAACAAAAAgAAAAEAAAADAAAAAwAAAAIAAAAEAAAABAAAAAQAAAAEAAAA")"),
        std::string(
            R"("encoding":"base64", "compression":"", "data":"AQAAAAEAAAACAAAAAgAAAAEAAAADAAAAAwAAAAIAAAAEAAAABAAAAAQAAAAEAAAA")"),
        std::string(
            R"("encoding":"base64", "compression":"zlib", "data":"eNpjZGBgYARiJigGsZmhGMRnQcMAAqgAIA==")"),
        std::string(
            R"("encoding":"base64", "compression":"gzip", "data":"H4sICAAAAAAC/2dyb3VuZABjZGBgYARiJigGsZmhGMRnQcMA89myLDAAAAA=")"));
    Files files;
    const Result<TiledMap> map = parse(groundData(data), files);
    REQUIRE(map.has_value());
    CHECK(map->tileLayers[0].gids == expected);
}

TEST_CASE("Tiled: broken base64 layer data names the layer", "[assets][tiled][encoding]") {
    const auto invalid = [](std::string_view data, std::string_view expected) {
        const Error error = parseError(groundData(data));
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    invalid(R"("encoding":"base64", "data":"AQAA*AAA")", "layer 'ground': 'data' is not base64 text");
    invalid(R"("encoding":"base64", "data":"AQAAAA==")",
            "layer 'ground': 'data' has 4 bytes, not 48 for 4x3 tiles");
    // 11 gids where 12 belong.
    invalid(R"("encoding":"base64", "compression":"zlib", "data":"eNpjZGBgYARiJigGsZmhGMRnQcIAAigAHA==")",
            "layer 'ground': 'data' is not zlib data of 4x3 tiles");
    // The gzip stream above with one bit of its checksum changed.
    invalid(
        R"("encoding":"base64", "compression":"gzip", "data":"H4sICAAAAAAC/2dyb3VuZABjZGBgYARiJigGsZmhGMRnQcMA8tmyLDAAAAA=")",
        "'data' is not gzip data of 4x3 tiles");
    invalid(R"("encoding":"base64", "compression":"lz4", "data":"")",
            "no layer data compression is called 'lz4'");
    invalid(R"("encoding":"base64", "data":[1, 2])", "base64 'data' must be a string, not array");
    invalid(R"("compression":"zlib", "data":[1, 1, 2, 2, 1, 3, 3, 2, 4, 4, 4, 4])",
            "layer 'ground': CSV layer data cannot have 'zlib' compression");
    // A gid read from base64 is checked like one from CSV: 11 is in no tileset.
    invalid(
        R"("encoding":"base64", "data":"AQAAAAEAAAACAAAAAgAAAAEAAAADAAAAAwAAAAIAAAAEAAAABAAAAAQAAAALAAAA")",
        "layer 'ground': tile (3, 2) has id 11, which is in no tileset");
}

TEST_CASE("Tiled: a layer larger than its data fails before the layer is allocated",
          "[assets][tiled][encoding]") {
    // 2147483647 x 2147483647 tiles would need 16 EiB: the data is checked against the size first.
    const auto huge = [](std::string_view data) {
        std::string text = groundData(data);
        for (const auto& [from, to] :
             {std::pair<std::string_view, std::string_view>{"\"height\":3,\n         \"id\":1",
                                                            "\"height\":2147483647,\n         \"id\":1"},
              {"\"width\":4,\n         \"x\":0", "\"width\":2147483647,\n         \"x\":0"}}) {
            const usize at = text.find(from);
            REQUIRE(at != std::string::npos);
            text.replace(at, from.size(), to);
        }
        return text;
    };
    const std::array<std::string_view, 3> data{
        R"("data":[1, 1, 2, 2, 1, 3, 3, 2, 4, 4, 4, 4])", R"("encoding":"base64", "data":"AQAAAA==")",
        R"("encoding":"base64", "compression":"zlib", "data":"eNpjZGBgYARiJigGsZmhGMRnQcMAAqgAIA==")"};
    for (const std::string_view layerData : data) {
        const Error error = parseError(huge(layerData));
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring("2147483647x2147483647"));
    }
}

TEST_CASE("Tiled: flipped and turned tiles keep their flags in the gids", "[assets][tiled][flip]") {
    // 10 flipped horizontally, 9 turned over the diagonal and flipped vertically (a quarter turn the other
    // way).
    const std::string text = edited("0, 10, 0, 0]", "0, 2147483658, 0, 0]");
    Files files;
    const Result<TiledMap> map = parse(text, files);
    REQUIRE(map.has_value());
    const TiledTileLayer* decor = map->findTileLayer("decor");
    REQUIRE(decor != nullptr);
    CHECK(decor->gid(1, 2) == (10U | kTiledGidFlipX));
    CHECK((decor->gid(1, 2) & kTiledGidIndexMask) == 10U);
    // The tileset of a flipped gid is the one of its tile.
    REQUIRE(map->tilesetOf(decor->gid(1, 2)) != nullptr);
    CHECK(map->tilesetOf(decor->gid(1, 2)) == map->tilesetOf(10));
    const std::string turned = edited("0, 10, 0, 0]", "0, 1610612745, 0, 0]"); // 9 | diagonal | flip y
    const Result<TiledMap> other = parse(turned, files);
    REQUIRE(other.has_value());
    CHECK(other->findTileLayer("decor")->gid(1, 2) == (9U | kTiledGidFlipDiagonal | kTiledGidFlipY));
}

TEST_CASE("Tiled: animated tiles keep their frames, in seconds", "[assets][tiled][animation]") {
    const auto withAnimation = [](std::string_view frames) {
        std::string tileset(kTerrain);
        const usize at = tileset.find(R"("id":3,)");
        REQUIRE(at != std::string::npos);
        tileset.insert(at, std::format(R"("animation":[{}], )", frames));
        return tileset;
    };
    Files files;
    files.byPath["assets://tiles/terrain.tsj"] =
        withAnimation(R"({"duration":100,"tileid":3},{"duration":250,"tileid":5})");
    const Result<TiledMap> map = parse(kLevel, files);
    REQUIRE(map.has_value());
    const TiledTileset& terrain = map->tilesets[0];
    const auto tile = std::ranges::find(terrain.tiles, 3U, &TiledTile::id);
    REQUIRE(tile != terrain.tiles.end());
    REQUIRE(tile->animation.size() == 2);
    CHECK(tile->animation[0].tileId == 3);
    CHECK(tile->animation[0].seconds == Catch::Approx(0.1F));
    CHECK(tile->animation[1].tileId == 5);
    CHECK(tile->animation[1].seconds == Catch::Approx(0.25F));
    CHECK(tile->properties.getBool("solid") == true); // the other properties are still there

    // A frame of a tile the tileset does not have, or of no time, fails and names the tile.
    files.byPath["assets://tiles/terrain.tsj"] = withAnimation(R"({"duration":100,"tileid":8})");
    const Result<TiledMap> outside = parse(kLevel, files);
    REQUIRE_FALSE(outside.has_value());
    CHECK_THAT(outside.error().message, ContainsSubstring("tile 3"));
    CHECK_THAT(outside.error().message, ContainsSubstring("an animation frame shows tile 8"));
    files.byPath["assets://tiles/terrain.tsj"] = withAnimation(R"({"duration":0,"tileid":1})");
    CHECK_FALSE(parse(kLevel, files).has_value());
}

TEST_CASE("Tiled: broken data fails with the layer and tile", "[assets][tiled]") {
    const auto invalid = [](std::string_view text, std::string_view expected) {
        const Error error = parseError(text);
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    invalid(edited("4, 4, 4, 4]", "4, 4, 4, 11]"),
            "layer 'ground': tile (3, 2) has id 11, which is in no tileset");
    invalid(edited("4, 4, 4, 4]", "4, 4, 4]"), "layer 'ground': 'data' has 11 tiles, not 12 (4x3)");
    invalid(edited("4, 4, 4, 4]", "4, 4, 4, \"x\"]"), "layer 'ground': tile (3, 2) is not a tile id");
    invalid(edited(R"( "height":3,)", R"( "height":"three",)"),
            "map: 'height' must be an integer, not string");
    invalid(edited(R"("tilecount":2,)", R"("tilecount":0,)"), "tileset 1 'props': 'tilecount' is 0, outside");
    invalid(std::string(kLevel).substr(0, 200), "line ");
    invalid(edited(R"("rotation":0,)", R"("rotation":0, "polygon":[{"x":0, "y":0}, {"x":8, "y":0}],)"),
            "layer 'spawns': object 1 'player': a polygon needs at least 3 points, not 2");
    invalid(edited(R"("rotation":0,)", R"("rotation":0, "polyline":[{"x":0, "y":"down"}],)"),
            "object 1 'player': 'y' must be a number, not string");
    invalid(edited(R"("rotation":0,)", R"("rotation":0, "gid":11,)"),
            "layer 'spawns': object 1 'player': its tile has id 11, which is in no tileset");
    invalid(edited(R"("rotation":0,)", R"("rotation":0, "gid":2147483648,)"), // the flip flag alone
            "object 1 'player': a tile object needs a tile");
    invalid(edited(R"("source":"..\/tiles\/terrain.tsj")", R"("source":"..\/..\/..\/terrain.tsj")"),
            "leaves the root of the mount point");

    Files files;
    files.byPath.clear(); // the external tileset is missing
    const Result<TiledMap> missing = parse(kLevel, files);
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);
    CHECK_THAT(missing.error().message, ContainsSubstring("tileset 'assets://tiles/terrain.tsj'"));
}

// ---- Infinite maps (#588) --------------------------------------------------------------------------------

namespace {

// The chunks of the layer 'ground' in kInfinite: tiles 1-4 at Tiled's tiles (-2, -2) to (-1, -1), and 5 and
// 6 at (2, 0) and (3, 1).
constexpr std::string_view kGroundChunks = R"([
        {"data":[1, 2, 3, 4], "height":2, "width":2, "x":-2, "y":-2},
        {"data":[5, 0, 0, 6], "height":2, "width":2, "x":2, "y":0}])";

// As Tiled 1.10 saves an infinite map with chunks of 2x2 tiles (its output chunk size): 'ground' in CSV,
// 'decor' in base64 compressed with zlib (the gids 7, 0, 0, 8) and 'empty' with no tiles.
constexpr std::string_view kInfinite = R"({ "compressionlevel":-1,
 "editorsettings":{"chunksize":{"height":2, "width":2}},
 "height":20,
 "infinite":true,
 "layers":[
        {"chunks":GROUND, "height":4, "id":1, "name":"ground", "opacity":1, "startx":-2, "starty":-2,
         "type":"tilelayer", "visible":true, "width":6, "x":0, "y":0},
        {"chunks":[{"data":"eJxjZ0AADiAGAACgABA=", "height":2, "width":2, "x":0, "y":0}],
         "compression":"zlib", "encoding":"base64", "height":2, "id":2, "name":"decor", "opacity":1,
         "startx":0, "starty":0, "type":"tilelayer", "visible":true, "width":2, "x":0, "y":0},
        {"chunks":[], "height":0, "id":3, "name":"empty", "opacity":1, "startx":0, "starty":0,
         "type":"tilelayer", "visible":true, "width":0, "x":0, "y":0}],
 "nextlayerid":4,
 "nextobjectid":1,
 "orientation":"orthogonal",
 "renderorder":"right-down",
 "tiledversion":"1.10.2",
 "tileheight":16,
 "tilesets":[
        {"columns":4, "firstgid":1, "image":"terrain.png", "imageheight":32, "imagewidth":64, "margin":0,
         "name":"terrain", "spacing":0, "tilecount":8, "tileheight":16, "tilewidth":16}],
 "tilewidth":16,
 "type":"map",
 "version":"1.10",
 "width":30
})";

// kInfinite with the chunks of 'ground' replaced by `chunks`.
std::string infiniteMap(std::string_view chunks) {
    std::string text(kInfinite);
    constexpr std::string_view kSlot = "GROUND";
    text.replace(text.find(kSlot), kSlot.size(), chunks);
    return text;
}

} // namespace

TEST_CASE("Tiled: an infinite map's chunks become one grid per layer, from its top-left chunk",
          "[assets][tiled][infinite]") {
    Files files;
    const Result<TiledMap> loaded = parse(infiniteMap(kGroundChunks), files);
    REQUIRE(loaded.has_value());
    const TiledMap& map = loaded.value();
    CHECK(map.infinite);
    CHECK(map.size == UVec2{30, 20}); // the size Tiled keeps for the map
    REQUIRE(map.tileLayers.size() == 3);

    // From (-2, -2) to (3, 1), with no tiles where no chunk is.
    const TiledTileLayer& ground = map.tileLayers[0];
    CHECK(ground.start == IVec2{-2, -2});
    CHECK(ground.size == UVec2{6, 4});
    CHECK(ground.gids == std::vector<u32>{1, 2, 0, 0, 0, 0, //
                                          3, 4, 0, 0, 0, 0, //
                                          0, 0, 0, 0, 5, 0, //
                                          0, 0, 0, 0, 0, 6});
    CHECK(ground.gid(4, 2) == 5); // Tiled's tile (2, 0)

    // The layer's encoding and compression hold for its chunks.
    const TiledTileLayer* decor = map.findTileLayer("decor");
    REQUIRE(decor != nullptr);
    CHECK(decor->start == IVec2{0, 0});
    CHECK(decor->size == UVec2{2, 2});
    CHECK(decor->gids == std::vector<u32>{7, 0, 0, 8});

    const TiledTileLayer* empty = map.findTileLayer("empty");
    REQUIRE(empty != nullptr);
    CHECK(empty->size == UVec2{0, 0});
    CHECK(empty->gids.empty());

    // A finite map's layers start at (0, 0).
    CHECK(parse(kLevel, files).value().tileLayers[0].start == IVec2{0, 0});
}

TEST_CASE("Tiled: broken chunks of an infinite map name the layer and the tile",
          "[assets][tiled][infinite]") {
    const auto fails = [](std::string_view chunks, ErrorCode code, std::string_view expected) {
        const Error error = parseError(infiniteMap(chunks));
        CHECK(error.code == code);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    // Errors of tiles use Tiled's tile coordinates, also left of and above (0, 0).
    fails(R"([{"data":[99, 0, 0, 0], "height":2, "width":2, "x":-2, "y":-2}])", ErrorCode::InvalidData,
          "layer 'ground': tile (-2, -2) has id 99, which is in no tileset");
    fails(R"([{"data":[1, 2, 3], "height":2, "width":2, "x":-2, "y":-2}])", ErrorCode::InvalidData,
          "layer 'ground': chunk (-2, -2): 'data' has 3 tiles, not 4 (2x2)");
    fails(R"([{"data":[1, 2, 3, 4], "height":2, "width":2, "x":0, "y":0},
              {"data":[1, 2, 3, 4], "height":2, "width":2, "x":1, "y":1}])",
          ErrorCode::InvalidData, "layer 'ground': chunk (1, 1) overlaps another chunk at tile (1, 1)");
    fails(R"([{"data":[1], "height":1, "width":1, "x":16777217, "y":0}])", ErrorCode::InvalidData,
          "layer 'ground': chunk 0: 'x' is 16777217, outside");
    // Two tiles 2^25 apart would need a grid of 2^25 tiles between them.
    fails(R"([{"data":[1], "height":1, "width":1, "x":-16777216, "y":0},
              {"data":[2], "height":1, "width":1, "x":16777215, "y":0}])",
          ErrorCode::Unsupported,
          "layer 'ground': its chunks span 33554432x1 tiles from tile (-16777216, 0)");
}

// ---- Text objects and templates (#588) -----------------------------------------------------------------

TEST_CASE("Tiled: a text object keeps its text and its style", "[assets][tiled][objects]") {
    const std::string text = edited(R"("objects":[)", R"("objects":[
        {"height":20, "id":7, "name":"sign", "rotation":0, "visible":true, "width":64, "x":8, "y":4,
         "text":{"bold":true, "color":"#ff0000", "fontfamily":"Serif", "halign":"center", "pixelsize":12,
                 "text":"Welcome\nhome", "valign":"bottom", "wrap":true}},
        {"height":16, "id":8, "name":"note", "rotation":0, "visible":true, "width":32, "x":0, "y":0,
         "text":{"text":"Hi"}},)");
    Files files;
    const Result<TiledMap> map = parse(text, files);
    REQUIRE(map.has_value());
    const TiledObjectLayer* spawns = map->findObjectLayer("spawns");
    REQUIRE(spawns != nullptr);

    const TiledObject& sign = spawns->objects[0];
    CHECK(sign.shape == TiledObjectShape::Text);
    CHECK(sign.position == Vec2{8.0F, 4.0F});
    CHECK(sign.size == Vec2{64.0F, 20.0F});
    CHECK(sign.text.text == "Welcome\nhome");
    CHECK(sign.text.fontFamily == "Serif");
    CHECK(sign.text.pixelSize == 12);
    CHECK(sign.text.wrap);
    CHECK(sign.text.bold);
    CHECK_FALSE(sign.text.italic);
    CHECK(sign.text.color.r == Approx(1.0F));
    CHECK(sign.text.color.g == Approx(0.0F));
    CHECK(sign.text.color.a == Approx(1.0F));
    CHECK(sign.text.align == TiledTextAlign::Center);
    CHECK(sign.text.verticalAlign == TiledTextVerticalAlign::Bottom);

    // Tiled leaves out what is as it is by default.
    const TiledText& note = spawns->objects[1].text;
    CHECK(note.text == "Hi");
    CHECK(note.fontFamily == "sans-serif");
    CHECK(note.pixelSize == 16);
    CHECK(note.color.r == Approx(0.0F));
    CHECK(note.kerning);
    CHECK(note.align == TiledTextAlign::Left);
    CHECK(note.verticalAlign == TiledTextVerticalAlign::Top);
    CHECK(spawns->objects[2].text.text.empty()); // the player, a rectangle
}

TEST_CASE("Tiled: a broken text object names the object", "[assets][tiled][objects]") {
    const auto invalid = [](std::string_view member, std::string_view expected) {
        const Error error =
            parseError(edited(R"("rotation":0,)", std::format(R"("rotation":0, {},)", member)));
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    invalid(R"("text":5)", "layer 'spawns': object 1 'player': 'text' must be an object, not");
    invalid(R"("text":{"text":"Hi", "halign":"middle"})",
            "object 1 'player': 'halign' is 'middle', not one of left, center, right, justify");
    invalid(R"("text":{"text":"Hi", "color":"red"})", "'color' is 'red', not a color");
}

namespace {

// A template, as Tiled 1.10 saves one in JSON, of a chest: a tile of the terrain tileset, which the template
// counts from 5 and the map from 1, with properties, one of them a file relative to the template.
constexpr std::string_view kChestTemplate = R"({ "object":
    {
     "gid":6,
     "height":16,
     "name":"chest",
     "properties":[
            {"name":"gold", "type":"int", "value":10},
            {"name":"locked", "type":"bool", "value":true},
            {"name":"sound", "type":"file", "value":"..\/audio\/open.wav"}],
     "rotation":0,
     "type":"loot",
     "visible":true,
     "width":16
    },
 "tileset":{"firstgid":5, "source":"..\/tiles\/terrain.tsj"},
 "type":"template"
})";

// kLevel with two chests placed from kChestTemplate before the player: one as it is, and one bigger, named
// and with more gold.
std::string twoChests() {
    return edited(R"("objects":[)", R"("objects":[
        {"id":8, "template":"..\/templates\/chest.tj", "x":32, "y":48},
        {"id":9, "name":"big chest", "properties":[{"name":"gold", "type":"int", "value":50}],
         "template":"..\/templates\/chest.tj", "width":32, "x":64, "y":48},)");
}

// Parses `text` with kChestTemplate as `chest` at assets://templates/chest.tj.
Result<TiledMap> parseWithTemplate(std::string_view text, std::string_view chest, Files& files) {
    files.byPath.emplace("assets://templates/chest.tj", std::string(chest));
    return parse(text, files);
}

} // namespace

TEST_CASE("Tiled: objects placed from a template have its fields under their own",
          "[assets][tiled][objects]") {
    Files files;
    const Result<TiledMap> map = parseWithTemplate(twoChests(), kChestTemplate, files);
    REQUIRE(map.has_value());
    const TiledObjectLayer* spawns = map->findObjectLayer("spawns");
    REQUIRE(spawns != nullptr);
    REQUIRE(spawns->objects.size() == 3);

    const TiledObject& chest = spawns->objects[0];
    CHECK(chest.id == 8);
    CHECK(chest.name == "chest");
    CHECK(chest.type == "loot");
    CHECK(chest.templatePath == "assets://templates/chest.tj");
    CHECK(chest.shape == TiledObjectShape::Tile);
    CHECK(chest.gid == 2); // the template's 6, counted from the map's first gid of the tileset
    CHECK(map->tilesetOf(chest.gid) == &map->tilesets[0]);
    CHECK(chest.position == Vec2{32.0F, 48.0F});
    CHECK(chest.size == Vec2{16.0F, 16.0F});
    CHECK(chest.properties.getInt("gold") == 10);
    CHECK(chest.properties.getBool("locked") == true);
    CHECK(chest.properties.getString("sound") == "assets://audio/open.wav"); // relative to the template

    // What the map sets wins; the rest is the template's, properties by name.
    const TiledObject& big = spawns->objects[1];
    CHECK(big.name == "big chest");
    CHECK(big.size == Vec2{32.0F, 16.0F});
    CHECK(big.gid == 2);
    CHECK(big.properties.getInt("gold") == 50);
    CHECK(big.properties.getBool("locked") == true);
    CHECK(big.properties.items.size() == 3);

    CHECK(spawns->objects[2].templatePath.empty());         // the player
    CHECK(files.reads["assets://templates/chest.tj"] == 1); // read once for both chests
    CHECK(map->tilesets[0].source == "assets://tiles/terrain.tsj");
    CHECK(map->tilesets[1].source.empty()); // embedded
}

TEST_CASE("Tiled: a template that does not read names its file", "[assets][tiled][objects]") {
    const auto fails = [](std::string_view chest, ErrorCode code, std::string_view expected) {
        Files files;
        const Result<TiledMap> map = parseWithTemplate(twoChests(), chest, files);
        REQUIRE_FALSE(map.has_value());
        CHECK(map.error().code == code);
        CHECK_THAT(map.error().message, ContainsSubstring(std::string(expected)));
    };
    const auto chestWith = [](std::string_view from, std::string_view to) {
        std::string text(kChestTemplate);
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    fails(chestWith(R"("source":"..\/tiles\/terrain.tsj")", R"("source":"..\/tiles\/other.tsj")"),
          ErrorCode::InvalidData,
          "template 'assets://templates/chest.tj': its tileset 'assets://tiles/other.tsj' is not one of the "
          "map's tilesets");
    fails(
        chestWith(R"("gid":6)", R"("gid":40)"), ErrorCode::InvalidData,
        "template 'assets://templates/chest.tj': its tile has id 40, which is not one of the 8 tiles of its "
        "tileset (ids 5 to 12)");
    fails(chestWith(R"("object":)", R"("object":3, "was":)"), ErrorCode::InvalidData,
          "template 'assets://templates/chest.tj': 'object' must be an object");
    fails("{", ErrorCode::InvalidData, "template 'assets://templates/chest.tj': line 1");

    const Error missing = parseError(twoChests()); // no template file
    CHECK(missing.code == ErrorCode::NotFound);
    CHECK_THAT(missing.message, ContainsSubstring("template 'assets://templates/chest.tj': File"));
}

// ---- Tile collision objects (#588) ----------------------------------------------------------------------

namespace {

// kLevel with the props tileset's tiles given collision shapes by Tiled's collision editor: `objects` for
// tile 0, and a triangle for tile 1.
std::string propsCollision(std::string_view objects) {
    return edited(R"("tilecount":2,)", std::format(R"("tilecount":2,
         "tiles":[
                {{"id":0, "objectgroup":{{"draworder":"index", "id":2, "name":"", "objects":{}, "opacity":1,
                  "type":"objectgroup", "visible":true, "x":0, "y":0}}}},
                {{"id":1, "objectgroup":{{"draworder":"index", "id":2, "name":"", "objects":[
                    {{"height":0, "id":1, "name":"", "polygon":[{{"x":0, "y":0}}, {{"x":16, "y":-16}},
                     {{"x":16, "y":0}}], "rotation":0, "type":"", "visible":true, "width":0, "x":0, "y":16}}],
                  "opacity":1, "type":"objectgroup", "visible":true, "x":0, "y":0}}}}],)",
                                                   objects));
}

} // namespace

TEST_CASE("Tiled: a tile's collision shapes are read with the tile", "[assets][tiled][collision]") {
    Files files;
    const Result<TiledMap> map = parse(propsCollision(R"([
        {"height":8, "id":1, "name":"top", "rotation":0, "type":"", "visible":true, "width":16, "x":0, "y":8},
        {"ellipse":true, "height":4, "id":2, "name":"", "rotation":0, "type":"", "visible":true, "width":4,
         "x":6, "y":2}])"),
                                       files);
    REQUIRE(map.has_value());
    const TiledTileset& props = map->tilesets[1];
    REQUIRE(props.tiles.size() == 2); // tiles with only collision shapes are kept
    const std::vector<TiledObject>& first = props.tiles[0].collision;
    REQUIRE(first.size() == 2);
    CHECK(first[0].name == "top");
    CHECK(first[0].shape == TiledObjectShape::Rectangle);
    CHECK(first[0].position == Vec2{0.0F, 8.0F});
    CHECK(first[0].size == Vec2{16.0F, 8.0F});
    CHECK(first[1].shape == TiledObjectShape::Ellipse);

    const std::vector<TiledObject>& second = props.tiles[1].collision;
    REQUIRE(second.size() == 1);
    CHECK(second[0].shape == TiledObjectShape::Polygon);
    CHECK(second[0].points == std::vector<Vec2>{{0.0F, 0.0F}, {16.0F, -16.0F}, {16.0F, 0.0F}});

    CHECK(map->tilesets[0].tiles[0].collision.empty()); // terrain's tile 3, with a property alone
}

TEST_CASE("Tiled: a broken collision shape names the tileset and the tile", "[assets][tiled][collision]") {
    const auto fails = [](std::string_view objects, ErrorCode code, std::string_view expected) {
        const Error error = parseError(propsCollision(objects));
        CHECK(error.code == code);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    fails(R"([{"gid":9, "height":16, "id":1, "width":16, "x":0, "y":16}])", ErrorCode::InvalidData,
          "tileset 1 'props': tile 0: collision object 1: a tile's collision is made of rectangles");
    fails(R"([{"id":1, "template":"..\/templates\/box.tj", "x":0, "y":0}])", ErrorCode::Unsupported,
          "tileset 1 'props': tile 0: collision object 1: a tile's collision objects cannot come from "
          "templates");
    fails(R"([{"id":1, "polygon":[{"x":0, "y":0}], "x":0, "y":0}])", ErrorCode::InvalidData,
          "tile 0: collision object 1: a polygon needs at least 3 points, not 1");
}

// ---- Wang sets (#729) -------------------------------------------------------------------------------------

namespace {

// A map with one embedded tileset of 4 tiles and a mixed Wang set of one color.
std::string wangMap(std::string_view wangsets) {
    return std::string(R"({"height":1,"width":1,"tilewidth":16,"tileheight":16,"infinite":false,
 "layers":[{"data":[1],"height":1,"id":1,"name":"ground","type":"tilelayer","width":1,"x":0,"y":0}],
 "tilesets":[{"firstgid":1,"name":"grass","image":"grass.png","imagewidth":32,"imageheight":32,
   "tilewidth":16,"tileheight":16,"columns":2,"tilecount":4,"margin":0,"spacing":0,"wangsets":)") +
           std::string(wangsets) + "}]}";
}

} // namespace

TEST_CASE("Tiled: the Wang sets of a tileset are read with their colors and tiles", "[assets][tiled]") {
    Files files;
    const Result<TiledMap> map = parse(wangMap(R"([{"name":"ground","type":"mixed",
        "colors":[{"name":"grass","color":"#ff0000","tile":-1,"probability":1}],
        "wangtiles":[{"tileid":0,"wangid":[0,0,0,0,0,0,0,0]},
                     {"tileid":3,"wangid":[1,1,1,1,1,1,1,1]}]}])"),
                                       files);
    REQUIRE(map.has_value());
    REQUIRE(map->tilesets.size() == 1);
    REQUIRE(map->tilesets[0].wangSets.size() == 1);
    const TiledWangSet& set = map->tilesets[0].wangSets[0];
    CHECK(set.name == "ground");
    CHECK(set.type == "mixed");
    CHECK(set.colorCount == 1);
    REQUIRE(set.tiles.size() == 2);
    CHECK(set.tiles[1].tileId == 3);
    CHECK(set.tiles[1].wangId == std::array<u8, 8>{1, 1, 1, 1, 1, 1, 1, 1});
}

TEST_CASE("Tiled: a Wang set that does not read names the tileset, the set and the tile", "[assets][tiled]") {
    Files files;
    const auto message = [&](std::string_view wangsets) {
        const Result<TiledMap> map = parse(wangMap(wangsets), files);
        return map ? std::string{} : map.error().message;
    };
    CHECK_THAT(message(R"([{"name":"g","type":"hexagonal","colors":[{}],"wangtiles":[]}])"),
               ContainsSubstring("edge, corner or mixed"));
    CHECK_THAT(
        message(
            R"([{"name":"g","type":"edge","colors":[{}],"wangtiles":[{"tileid":9,"wangid":[0,0,0,0,0,0,0,0]}]}])"),
        ContainsSubstring("tile 9"));
    CHECK_THAT(
        message(R"([{"name":"g","type":"edge","colors":[{}],"wangtiles":[{"tileid":1,"wangid":[0,0,0]}]}])"),
        ContainsSubstring("8 numbers"));
    CHECK_THAT(
        message(
            R"([{"name":"g","type":"edge","colors":[{}],"wangtiles":[{"tileid":1,"wangid":[0,0,0,0,0,0,0,5]}]}])"),
        ContainsSubstring("0 to 1"));
    CHECK(message("[]").empty()); // no sets is fine
}

// ---- Groups, image layers, parallax and tint (#588) -------------------------------------------------------

namespace {

// As Tiled 1.10 saves a 2x1 map with a group "background" (a sky image and a group "hills" of tiles) under
// an object layer.
constexpr std::string_view kLayered = R"({ "height":1,
 "infinite":false,
 "layers":[
        {
         "id":4,
         "layers":[
                {
                 "id":1,
                 "image":"..\/images\/sky.png",
                 "name":"sky",
                 "offsetx":1,
                 "offsety":0,
                 "opacity":1,
                 "parallaxx":0.5,
                 "repeatx":true,
                 "type":"imagelayer",
                 "visible":true,
                 "x":0,
                 "y":0
                },
                {
                 "id":5,
                 "layers":[
                        {
                         "data":[1, 0],
                         "height":1,
                         "id":2,
                         "name":"near",
                         "offsetx":2,
                         "offsety":3,
                         "opacity":0.8,
                         "parallaxy":0.75,
                         "type":"tilelayer",
                         "visible":true,
                         "width":2,
                         "x":0,
                         "y":0
                        }],
                 "name":"hills",
                 "opacity":1,
                 "tintcolor":"#ffffff",
                 "type":"group",
                 "visible":false,
                 "x":0,
                 "y":0
                }],
         "name":"background",
         "offsetx":4,
         "offsety":2,
         "opacity":0.5,
         "parallaxx":0.5,
         "tintcolor":"#80ff0000",
         "type":"group",
         "visible":true,
         "x":0,
         "y":0
        },
        {
         "draworder":"topdown",
         "id":3,
         "name":"spawns",
         "objects":[],
         "offsetx":3,
         "offsety":-1,
         "opacity":1,
         "tintcolor":"#33660a",
         "type":"objectgroup",
         "visible":true,
         "x":0,
         "y":0
        }],
 "orientation":"orthogonal",
 "parallaxoriginx":8,
 "parallaxoriginy":-4,
 "tileheight":16,
 "tilesets":[
        {
         "columns":1,
         "firstgid":1,
         "image":"grass.png",
         "imageheight":16,
         "imagewidth":16,
         "margin":0,
         "name":"grass",
         "spacing":0,
         "tilecount":1,
         "tileheight":16,
         "tilewidth":16
        }],
 "tilewidth":16,
 "type":"map",
 "version":"1.10",
 "width":2
})";

// kLayered with `from` replaced by `to`, which must occur in it.
std::string layeredEdited(std::string_view from, std::string_view to) {
    std::string text(kLayered);
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

} // namespace

TEST_CASE("Tiled: the layers of groups take their groups' names, offsets, opacity, parallax and tint",
          "[assets][tiled][layers]") {
    Files files;
    const Result<TiledMap> loaded = parse(kLayered, files);
    REQUIRE(loaded.has_value());
    const TiledMap& map = loaded.value();
    CHECK(map.parallaxOrigin == Vec2{8.0F, -4.0F});
    // #80ff0000 is half transparent red: full and no channels are the same in sRGB and linear.
    const auto halfRed = [](const Color& tint) {
        CHECK(tint.r == Approx(1.0F));
        CHECK(tint.g == 0.0F);
        CHECK(tint.b == 0.0F);
        CHECK(tint.a == Approx(128.0F / 255.0F));
    };

    REQUIRE(map.tileLayers.size() == 1);
    const TiledTileLayer& tiles = map.tileLayers[0];
    CHECK(tiles.name == "background/hills/near");
    CHECK(map.findTileLayer("background/hills/near") == &tiles);
    CHECK(map.findTileLayer("near") == nullptr);
    CHECK_FALSE(tiles.visible); // its group "hills" is hidden
    CHECK(tiles.opacity == Approx(0.5F * 0.8F));
    CHECK(tiles.offset == Vec2{4.0F + 2.0F, 2.0F + 3.0F});
    CHECK(tiles.parallax == Vec2{0.5F, 0.75F});
    halfRed(tiles.tint); // "hills" is white
    CHECK(tiles.gids == std::vector<u32>{1, 0});

    REQUIRE(map.imageLayers.size() == 1);
    const TiledImageLayer& sky = map.imageLayers[0];
    CHECK(map.findImageLayer("background/sky") == &sky);
    CHECK(sky.image == "assets://images/sky.png"); // relative to the map
    CHECK(sky.repeatX);
    CHECK_FALSE(sky.repeatY);
    CHECK(sky.visible);
    CHECK(sky.opacity == 0.5F);
    CHECK(sky.offset == Vec2{5.0F, 2.0F});
    CHECK(sky.parallax == Vec2{0.25F, 1.0F});
    halfRed(sky.tint);

    const TiledObjectLayer* spawns = map.findObjectLayer("spawns");
    REQUIRE(spawns != nullptr);
    CHECK(spawns->offset == Vec2{3.0F, -1.0F});
    CHECK(spawns->parallax == Vec2{1.0F});
    // #33660a in sRGB as linear values; 0x0a is on the curve's straight part.
    CHECK(spawns->tint.r == Approx(0.0331048F));
    CHECK(spawns->tint.g == Approx(0.1328683F));
    CHECK(spawns->tint.b == Approx(0.0030353F));
    CHECK(spawns->tint.a == 1.0F);

    // The sky is under the hills, and both are under the spawns.
    CHECK(sky.order == 0);
    CHECK(tiles.order == 1);
    CHECK(spawns->order == 2);
}

TEST_CASE("Tiled: an image layer without an image loads with an empty path", "[assets][tiled][layers]") {
    Files files;
    const Result<TiledMap> map =
        parse(layeredEdited(R"("image":"..\/images\/sky.png",)", R"("image":"",)"), files);
    REQUIRE(map.has_value());
    REQUIRE(map->imageLayers.size() == 1);
    CHECK(map->imageLayers[0].image.empty());
}

TEST_CASE("Tiled: broken layers name the layer with its groups", "[assets][tiled][layers]") {
    const auto invalid = [](std::string_view text, std::string_view expected) {
        const Error error = parseError(text);
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    invalid(layeredEdited(R"("tintcolor":"#80ff0000")", R"("tintcolor":"red")"),
            "layer 'background': 'tintcolor' is 'red', not a color like #RRGGBB or #AARRGGBB");
    invalid(layeredEdited(R"("tintcolor":"#80ff0000")", R"("tintcolor":"#80ff000")"), "not a color");
    invalid(layeredEdited(R"("tintcolor":"#80ff0000")", R"("tintcolor":"#80ff00 0")"), "not a color");
    invalid(layeredEdited(R"("tintcolor":"#ffffff")", R"("tintcolor":7)"),
            "layer 'background/hills': 'tintcolor' must be a string, not integer");
    invalid(layeredEdited(R"("parallaxy":0.75,)", R"("parallaxy":"far",)"),
            "layer 'background/hills/near': 'parallaxy' must be a number, not string");
    invalid(layeredEdited(R"("data":[1, 0],)", R"("data":[1, 2],)"),
            "layer 'background/hills/near': tile (1, 0) has id 2, which is in no tileset");
    invalid(layeredEdited(R"("type":"imagelayer")", R"("type":"lightlayer")"),
            "layer 'background/sky': no layer type is called 'lightlayer'");
    invalid(layeredEdited(R"("repeatx":true,)", R"("repeatx":1,)"),
            "layer 'background/sky': 'repeatx' must be a boolean, not integer");

    // Groups in groups, 65 deep.
    std::string deep = R"({"height":1,"width":1,"tilewidth":16,"tileheight":16,"layers":[)";
    for (int i = 0; i < 65; ++i) {
        deep += R"({"name":"g","type":"group","layers":[)";
    }
    for (int i = 0; i < 65; ++i) {
        deep += "]}";
    }
    deep += "]}";
    invalid(deep, "groups are nested more than 64 deep");
}
