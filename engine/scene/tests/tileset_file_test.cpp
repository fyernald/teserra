// Tileset files (#1033): what a `.ttileset` says, written and read again, built into a Tileset with its
// terrains, and loaded through the registry with its texture.

#include <teserra/scene/tileset_file.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace teserra;
using namespace teserra::scene;

namespace {

// Four 16 x 16 tiles in a texture of 32 x 32.
constexpr const char* kFile = R"({
  "version": 1,
  "texture": "terrain.png",
  "grid": {"cellSize": [16, 16]},
  "tiles": [{"id": 2, "solid": true, "shape": "slope", "oneWay": true},
            {"id": 4, "animation": [{"tile": 3, "seconds": 0.25}, {"tile": 4, "seconds": 0.25}]}],
  "terrains": [{"name": "Grass", "kind": "edges",
                "tiles": [1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4]}]
})";

struct Files {
    Files()
        : device(rhi::null::createHeadlessDevice({})) {
        files.addTextFile("/game/tiles/terrain.ttileset", kFile);
        REQUIRE(mounts.mount("assets", "/game"));
        REQUIRE_NOTHROW(registerSceneAssetLoaders(registry));
        texture = registry.load<renderer::Texture>(
            "assets://tiles/terrain.png", [&]() -> Result<renderer::Texture> {
                TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                                   device->createTexture({.width = 32, .height = 32}));
                return renderer::Texture(*device, handle, {32, 32});
            });
    }

    std::unique_ptr<rhi::null::NullDevice> device;
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    assets::Asset<renderer::Texture> texture;
};

} // namespace

TEST_CASE("Tileset files: read what the file says, and write it back the same",
          "[scene][tilemap][tileset_file]") {
    const Result<TilesetDef> def = parseTilesetDef(kFile);
    REQUIRE(def.has_value());
    CHECK(def->texture == "terrain.png");
    CHECK(def->cellSize == UVec2{16U, 16U});
    CHECK(def->properties(1) == TileProperties{});
    CHECK(def->properties(2).solid);
    CHECK(def->properties(2).shape == TileShape::Slope);
    CHECK(def->properties(2).oneWay);
    CHECK(def->properties(4).animation.size() == 2);
    REQUIRE(def->terrains.size() == 1);
    CHECK(def->terrains[0].name == "Grass");
    CHECK(def->terrains[0].kind == TerrainKind::Edges);

    const std::string written = writeTilesetDef(*def);
    const Result<TilesetDef> again = parseTilesetDef(written);
    REQUIRE(again.has_value());
    CHECK(*again == *def);
    CHECK(writeTilesetDef(*again) == written);
}

TEST_CASE("Tileset files: what is wrong is named", "[scene][tilemap][tileset_file]") {
    const auto error = [](const char* text) {
        const Result<TilesetDef> def = parseTilesetDef(text);
        REQUIRE_FALSE(def.has_value());
        CHECK(def.error().code == ErrorCode::InvalidData);
        return def.error().message;
    };
    CHECK(error("not json").find("JSON") != std::string::npos);
    CHECK(error(R"({"version": 2, "texture": "a.png", "grid": {"cellSize": [16, 16]}})").find("version") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "grid": {"cellSize": [16, 16]}})").find("texture") != std::string::npos);
    CHECK(error(R"({"version": 1, "texture": "a.png", "grid": {"cellSize": [0, 16]}})").find("cellSize") !=
          std::string::npos);
    CHECK(error(R"({"version": 1, "texture": "a.png", "grid": {"cellSize": [16, 16]},
                   "tiles": [{"id": 1, "shape": "round"}]})")
              .find("shape") != std::string::npos);
    CHECK(error(R"({"version": 1, "texture": "a.png", "grid": {"cellSize": [16, 16]},
                   "tiles": [{"id": 1, "solid": true}, {"id": 1, "solid": true}]})")
              .find("twice") != std::string::npos);
    CHECK(error(R"({"version": 1, "texture": "a.png", "grid": {"cellSize": [16, 16]},
                   "terrains": [{"name": "Sand", "kind": "edges", "tiles": [1, 2]}]})")
              .find("16") != std::string::npos);
    CHECK(error(R"({"version": 1, "texture": "a.png", "grid": {"cellSize": [16, 16]},
                   "terrains": [{"name": "Sand", "kind": "hills", "tiles": []}]})")
              .find("kind") != std::string::npos);
}

TEST_CASE("Tileset files: a tile set to its defaults again is left out of the file",
          "[scene][tilemap][tileset_file]") {
    TilesetDef def{.texture = "a.png"};
    def.properties(3).solid = true;
    CHECK(writeTilesetDef(def).find("\"id\": 3") != std::string::npos);
    def.properties(3).solid = false;
    CHECK(writeTilesetDef(def).find("\"id\"") == std::string::npos);
}

TEST_CASE("Tileset files: a terrain's slots follow the neighbors its tiles are drawn for",
          "[scene][tilemap][tileset_file]") {
    for (const TerrainKind kind : {TerrainKind::Edges, TerrainKind::Blob, TerrainKind::Corners}) {
        for (usize slot = 0; slot < terrainTileCount(kind); ++slot) {
            CHECK(terrainSlot(kind, terrainSlotMask(kind, slot)) == slot);
        }
    }
    CHECK(terrainSlot(TerrainKind::Edges, neighbor::kNorth | neighbor::kWest) == 9U);
    CHECK(terrainSlot(TerrainKind::Corners, neighbor::kNorthEast) == 1U);
    // A blob corner without both its sides is no corner.
    CHECK(terrainSlot(TerrainKind::Blob, neighbor::kNorthEast) == 0U);

    // A terrain made from its table picks the tile of each slot.
    std::vector<TileId> tiles(kEdgeTileCount);
    for (usize slot = 0; slot < tiles.size(); ++slot) {
        tiles[slot] = static_cast<TileId>(slot + 1);
    }
    const Terrain terrain = makeTerrain(TerrainKind::Edges, tiles);
    CHECK(terrain.tileFor(neighbor::kNorth | neighbor::kWest) == 10U);
    CHECK(std::vector<TileId>(terrain.tiles().begin(), terrain.tiles().end()) == tiles);
}

TEST_CASE("Tileset files: loaded through the registry with their texture and terrains",
          "[scene][tilemap][tileset_file]") {
    Files files;
    const assets::Asset<Tileset> tileset = files.registry.load<Tileset>("assets://tiles/terrain.ttileset");
    REQUIRE(tileset.isLoaded());
    CHECK(tileset.get().tileCount() == 4);
    CHECK(tileset.get().isSolid(2));
    CHECK(tileset.get().collision(2).shape == TileShape::Slope);
    CHECK(tileset.get().isAnimated(4));
    REQUIRE(tileset.get().terrains().size() == 1);
    CHECK(tileset.get().terrainName(0) == "Grass");
    CHECK(tileset.get().terrains()[0].tileFor(neighbor::kSouth) == 2U);

    // A file changed on disk replaces the tileset in place; one that does not read leaves it.
    Result<TilesetDef> def = parseTilesetDef(kFile);
    REQUIRE(def.has_value());
    def->properties(1).solid = true;
    def->terrains.push_back(TerrainDef::empty("Water", TerrainKind::Corners));
    files.files.addTextFile("/game/tiles/terrain.ttileset", writeTilesetDef(*def));
    static_cast<void>(files.registry.reloadChanged());
    REQUIRE(files.registry.reloadChanged() == 1);
    CHECK(tileset.get().isSolid(1));
    CHECK(tileset.get().terrains().size() == 2);
    const test::LogCapture logs;
    files.files.addTextFile("/game/tiles/terrain.ttileset", "{");
    static_cast<void>(files.registry.reloadChanged());
    static_cast<void>(files.registry.reloadChanged());
    CHECK(tileset.get().terrains().size() == 2);
}

TEST_CASE("Tileset files: a grid with no whole cell in the texture is an error",
          "[scene][tilemap][tileset_file]") {
    Files files;
    TilesetDef def{.texture = "terrain.png", .cellSize = {64U, 64U}};
    const Result<Tileset> built = buildTileset(def, files.texture);
    REQUIRE_FALSE(built.has_value());
    CHECK(built.error().code == ErrorCode::InvalidData);
}

TEST_CASE("Tileset files: a tile marked for the sides it is drawn for goes in that slot, and only there",
          "[scene][tilemap][tileset_file]") {
    TerrainDef grass = TerrainDef::empty("Grass", TerrainKind::Blob);
    grass.assign(7, neighbor::kNorth | neighbor::kEast | neighbor::kNorthEast);
    CHECK(grass.maskOf(7) == std::optional<u8>(neighbor::kNorth | neighbor::kEast | neighbor::kNorthEast));
    grass.assign(7, neighbor::kSouth);
    CHECK(grass.maskOf(7) == std::optional<u8>(neighbor::kSouth));
    CHECK(std::ranges::count(grass.tiles, TileId{7}) == 1);
    grass.remove(7);
    CHECK_FALSE(grass.maskOf(7).has_value());
    CHECK_FALSE(grass.maskOf(kNoTile).has_value());
}
