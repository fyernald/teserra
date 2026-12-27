// The tilemap brush and the Tiles panel (#1033): a terrain painted with the brush gives the tiles that the
// engine's terrains give in code, a stroke and a generation are one step each, a generation with the same
// seed is the same, and the panel's palette, collision and terrain sides write the tileset's file.

#include <teserra/editor/panels/tiles.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/editor/tile_edits.hpp>
#include <teserra/editor/tile_tool.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tileset_file.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::editor;
using scene::kNoTile;
using scene::TileId;
using teserra::editor::test::undo;
using teserra::editor::test::WindowFrames;

namespace {

// 20 tiles of 16 x 16 texels, the first 16 an edges terrain, tile 2 solid; 17 to 20 are no terrain's.
constexpr std::string_view kTileset = R"({
  "version": 1,
  "texture": "terrain.png",
  "grid": {"cellSize": [16, 16]},
  "tiles": [{"id": 2, "solid": true}],
  "terrains": [{"name": "Grass", "kind": "edges",
                "tiles": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]}]
})";

constexpr std::string_view kTilesetPath = "assets://tiles/terrain.ttileset";

// A project with a tileset file, and a document with a tilemap that uses it.
struct Project {
    Project()
        : device(rhi::null::createHeadlessDevice({})) {
        files.addTextFile("/game/assets/tiles/terrain.ttileset", kTileset);
        REQUIRE(mounts.mount("assets", "/game/assets"));
        scene::registerSceneAssetLoaders(registry);
        texture = registry.load<renderer::Texture>(
            "assets://tiles/terrain.png", [&]() -> Result<renderer::Texture> {
                TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                                   device->createTexture({.width = 80, .height = 64}));
                return renderer::Texture(*device, handle, {80, 64});
            });
        const Result<ecs::Entity> made = newTilemap(document, "Ground", kTilesetPath);
        REQUIRE(made.has_value());
        map = made.value_or(ecs::Entity{});
        tool.setMap(document.idOf(map));
    }

    [[nodiscard]] const scene::TilemapLayer& layer(usize index = 0) {
        return document.world().get<scene::Tilemap>(map).layers[index];
    }
    // What the brush gets with the mouse over the center of `cell`.
    static ViewPointer at(IVec2 cell, bool pressed, bool down, bool released) {
        return ViewPointer{.world = Vec2{cell} + Vec2{0.5F},
                           .visible = Aabb{.min = {-8.0F, -8.0F, 0.0F}, .max = {8.0F, 8.0F, 0.0F}},
                           .over = true,
                           .pressed = pressed,
                           .down = down,
                           .released = released};
    }
    // A press at `from`, a drag over `through` and a release at the last of them.
    void stroke(IVec2 from, std::initializer_list<IVec2> through) {
        tool.pointer(document, at(from, true, true, false));
        IVec2 last = from;
        for (const IVec2 cell : through) {
            tool.pointer(document, at(cell, false, true, false));
            last = cell;
        }
        tool.pointer(document, at(last, false, false, true));
    }

    std::unique_ptr<rhi::null::NullDevice> device;
    teserra::test::MemoryFileSystem files{"/game"};
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    assets::Asset<renderer::Texture> texture;
    scene::Scene edited{"Edited"};
    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema, {.assets = &registry, .files = &mounts}};
    ecs::Entity map{};
    TileTool tool;
};

} // namespace

TEST_CASE("TileTool: a terrain painted over 64 x 64 cells gives the tiles paintTerrain() gives in code",
          "[editor][tiles]") {
    Project project;
    const scene::Tileset* tileset = project.tool.tileset(project.document);
    REQUIRE(tileset != nullptr);
    REQUIRE(tileset->terrains().size() == 1);
    project.tool.setChoice(TileChoice{.terrain = 0});
    project.tool.setKind(TileToolKind::Rectangle);
    REQUIRE(project.tool.takesPointer(project.document));
    const usize before = project.document.history().size();
    project.tool.pointer(project.document, Project::at({0, 0}, true, true, false));
    project.tool.pointer(project.document, Project::at({40, 20}, false, true, false));
    project.tool.pointer(project.document, Project::at({63, 63}, false, false, true));
    CHECK(project.document.history().size() == before + 1);

    scene::TilemapLayer expected("Ground");
    for (i32 y = 0; y < 64; ++y) {
        for (i32 x = 0; x < 64; ++x) {
            scene::paintTerrain(expected, tileset->terrains()[0], {x, y});
        }
    }
    bool same = true;
    for (i32 y = -1; y <= 64 && same; ++y) {
        for (i32 x = -1; x <= 64 && same; ++x) {
            same = project.layer().tile({x, y}) == expected.tile({x, y});
        }
    }
    CHECK(same);
    CHECK(project.layer().tile({10, 10}) == 16U); // surrounded
    CHECK(undo(project.document));
    CHECK(project.layer().tile({10, 10}) == kNoTile);
}

TEST_CASE("TileTool: a stroke paints the cells the mouse goes over, as one step, and erase empties them",
          "[editor][tiles]") {
    Project project;
    project.tool.setChoice(TileChoice{.tile = 17});
    project.tool.setKind(TileToolKind::Paint);
    const usize before = project.document.history().size();
    project.stroke({0, 0}, {{1, 0}, {4, 0}});
    CHECK(project.document.history().size() == before + 1);
    for (i32 x = 0; x <= 4; ++x) {
        CHECK(project.layer().tile({x, 0}) == 17U); // the cells between two moves of the mouse too
    }
    CHECK(project.tool.hoveredCell() == IVec2{4, 0});

    project.tool.setKind(TileToolKind::Erase);
    project.stroke({2, 0}, {{3, 0}});
    CHECK(project.document.history().size() == before + 2);
    CHECK(project.layer().tile({2, 0}) == kNoTile);
    CHECK(project.layer().tile({4, 0}) == 17U);
    CHECK(undo(project.document));
    CHECK(project.layer().tile({2, 0}) == 17U);
}

TEST_CASE("TileTool: fill takes the area round the cell up to the edge of the view, and pick takes a tile",
          "[editor][tiles]") {
    Project project;
    project.tool.setChoice(TileChoice{.tile = 3});
    project.tool.setKind(TileToolKind::Fill);
    project.tool.pointer(project.document, Project::at({0, 0}, true, true, false));
    // The view shows -8 to 8: the fill ends a cell past its edges.
    CHECK(project.layer().tile({-8, -8}) == 3U);
    CHECK(project.layer().tile({8, 8}) == 3U);
    CHECK(project.layer().tile({20, 0}) == kNoTile);

    project.tool.setKind(TileToolKind::Pick);
    project.tool.setChoice(TileChoice{.tile = 9});
    project.tool.pointer(project.document, Project::at({1, 1}, true, true, false));
    CHECK(project.tool.choice() == TileChoice{.tile = 3, .terrain = 0}); // tile 3 is one of Grass's
    CHECK(project.tool.kind() == TileToolKind::Paint);

    // Without a kind the viewport keeps the mouse.
    project.tool.setKind(std::nullopt);
    CHECK_FALSE(project.tool.takesPointer(project.document));
}

TEST_CASE("TileGeneration: the same seed and rules make the same area, painted as one step",
          "[editor][tiles]") {
    Project project;
    TileGeneration land{.seed = 7, .area = {.min = {0, 0}, .max = {47, 47}}, .kinds = 3};
    CHECK(land.layout() == land.layout());
    TileGeneration other = land;
    other.seed = 8;
    CHECK_FALSE(other.layout() == land.layout());
    TileGeneration rooms{.generator = TileGenerator::Rooms, .seed = 3};
    CHECK(rooms.layout() == rooms.layout());

    // Unchosen kinds take the tileset's terrains, then its tiles.
    const scene::Tileset* tileset = project.tool.tileset(project.document);
    CHECK(land.brushFor(0, tileset) == TileChoice{.tile = kNoTile, .terrain = 0});
    CHECK(land.brushFor(1, tileset) == TileChoice{.tile = 2});
    land.brushes = {TileChoice{.tile = 4}};
    CHECK(land.brushFor(0, tileset) == TileChoice{.tile = 4});
}

TEST_CASE("TileTool: the cell under a point follows the map's transform", "[editor][tiles]") {
    scene::Tilemap map{.tileSize = {2.0F, 1.0F}};
    Mat4 moved{1.0F};
    moved[3] = Vec4{10.0F, 0.0F, 0.0F, 1.0F};
    CHECK(tileCellAt(map, moved, {10.5F, 0.5F}) == IVec2{0, 0});
    CHECK(tileCellAt(map, moved, {13.0F, 2.5F}) == IVec2{1, 2});
    const scene::TileRect cells =
        tileCellsIn(map, Mat4{1.0F}, Aabb{.min = {0.0F, 0.0F, 0.0F}, .max = {4.0F, 4.0F, 0.0F}});
    CHECK(cells.contains({0, 0}));
    CHECK(cells.contains({2, 4}));
}

namespace {

// The window with a viewport and the Tiles panel on the project.
struct TilesWindow {
    TilesWindow() {
        addStandardActions(window, project.document);
        window.addPanel(std::make_unique<ViewportPanel>());
        auto panel = std::make_unique<TilesPanel>(&project.mounts);
        tiles = panel.get();
        window.addPanel(std::move(panel));
        frames.build(window, project.document);
        viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
        REQUIRE(viewport != nullptr);
    }

    [[nodiscard]] scene::TilesetDef fileOnDisk() {
        const Result<std::vector<std::byte>> bytes = project.mounts.readFile(kTilesetPath);
        REQUIRE(bytes.has_value());
        const Result<scene::TilesetDef> def = scene::parseTilesetDef(
            std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size())); // NOLINT
        REQUIRE(def.has_value());
        return def.value_or(scene::TilesetDef{});
    }

    Project project;
    WindowFrames frames;
    EditorWindow window;
    TilesPanel* tiles = nullptr;
    ViewportPanel* viewport = nullptr;
};

} // namespace

TEST_CASE(
    "TilesPanel: the selected map's palette, a tile picked to paint, and its collision written to the file",
    "[editor][tiles][window]") {
    TilesWindow fixture;
    WindowFrames& frames = fixture.frames;
    TilesPanel& panel = *fixture.tiles;
    Document& document = fixture.project.document;
    document.select(std::span<const ecs::Entity>(&fixture.project.map, 1));
    frames.settle();
    CHECK(panel.tool().map() == document.idOf(fixture.project.map));
    CHECK(frames.textOf(panel.layerButton()) == "Ground");
    CHECK(frames.textOf(panel.statusText()) == "20 tiles, 1 terrains");
    REQUIRE(panel.tilesetFile() != nullptr);

    // A tile of the palette: the brush paints it, and its collision shows.
    frames.click(panel.tileButton(2));
    CHECK(panel.tool().choice() == TileChoice{.tile = 2});
    CHECK(panel.tool().kind() == TileToolKind::Paint);
    CHECK(panel.inspectedTile() == 2U);
    CHECK(frames.textOf(panel.shapeButton()) == "full");

    frames.click(panel.shapeButton());
    CHECK(frames.textOf(panel.shapeButton()) == "half-bottom");
    frames.click(panel.oneWayCheck());
    CHECK(fixture.fileOnDisk().properties(2).shape == scene::TileShape::HalfBottom);
    CHECK(fixture.fileOnDisk().properties(2).oneWay);
    CHECK(fixture.fileOnDisk().properties(2).solid); // kept
    // Each change of the file is a step that undo takes back from the file.
    CHECK(fixture.project.document.undoLabel() == "Edit tileset");
    CHECK(undo(fixture.project.document));
    CHECK_FALSE(fixture.fileOnDisk().properties(2).oneWay);
    CHECK(teserra::editor::test::redo(fixture.project.document));
    frames.settle();
    // The map's tileset has it at once.
    const scene::Tileset* tileset = panel.tool().tileset(document);
    REQUIRE(tileset != nullptr);
    CHECK(tileset->collision(2).shape == scene::TileShape::HalfBottom);

    // The terrain's sides: tile 2 is drawn for the north side of Grass; it becomes the tile for east too.
    frames.click(panel.terrainButton(0));
    CHECK(panel.tool().choice().terrain == 0U);
    frames.click(panel.sideButton(scene::neighbor::kEast));
    const scene::TerrainDef grass = fixture.fileOnDisk().terrains[0];
    CHECK(grass.maskOf(2) == std::optional<u8>(scene::neighbor::kNorth | scene::neighbor::kEast));
    frames.click(panel.sideButton(0)); // out of the terrain
    CHECK_FALSE(fixture.fileOnDisk().terrains[0].maskOf(2).has_value());
}

TEST_CASE(
    "TilesPanel: a stroke in the viewport paints, layers are added and chosen, a generation is one step",
    "[editor][tiles][window]") {
    TilesWindow fixture;
    WindowFrames& frames = fixture.frames;
    TilesPanel& panel = *fixture.tiles;
    Document& document = fixture.project.document;
    document.select(std::span<const ecs::Entity>(&fixture.project.map, 1));
    frames.settle();
    frames.click(panel.tileButton(7));
    REQUIRE(panel.tool().kind() == TileToolKind::Paint);

    // A drag across the middle of the view paints a line of tiles, one step.
    fixture.viewport->camera().height = 10.0F;
    fixture.viewport->camera().center = Vec2{0.5F}; // the middle of the view is the middle of cell (0, 0)
    frames.settle();
    const usize before = document.history().size();
    const Rect view = frames.rectOf(fixture.viewport->view());
    const Vec2 middle = view.position + (view.size * 0.5F);
    frames.mouse(middle);
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = true});
    frames.frame();
    frames.mouse(middle + Vec2{view.size.y * 0.2F, 0.0F}); // two units to the right
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = false});
    frames.frame();
    frames.settle();
    CHECK(document.history().size() == before + 1);
    CHECK(fixture.project.layer().tile({0, 0}) == 7U);
    CHECK(fixture.project.layer().tile({1, 0}) == 7U);
    CHECK(document.selection().size() == 1); // the brush does not select

    frames.click(panel.addLayerButton());
    CHECK(document.world().get<scene::Tilemap>(fixture.project.map).layers.size() == 2);
    CHECK(panel.tool().layer() == 1U);
    CHECK(frames.textOf(panel.layerButton()) == "Layer 2");
    frames.click(panel.layerButton());
    CHECK(panel.tool().layer() == 0U);

    // Generate land on the first layer: one step, and the same again after an undo.
    panel.generation().area = {.min = {-20, -20}, .max = {-5, -5}};
    const usize steps = document.history().size();
    frames.click(panel.generateButton());
    CHECK(document.history().size() == steps + 1);
    const scene::TilemapLayer generated = fixture.project.layer();
    CHECK(undo(document));
    frames.click(panel.generateButton());
    bool same = true;
    for (i32 y = -20; y <= -5; ++y) {
        for (i32 x = -20; x <= -5; ++x) {
            same = same && fixture.project.layer().tile({x, y}) == generated.tile({x, y});
        }
    }
    CHECK(same);
}

TEST_CASE("TilesPanel: New tilemap makes one, selected, to paint with a tileset dropped on it later",
          "[editor][tiles][window]") {
    TilesWindow fixture;
    WindowFrames& frames = fixture.frames;
    TilesPanel& panel = *fixture.tiles;
    frames.settle();
    frames.click(panel.newMapButton());
    frames.settle();
    const std::optional<ecs::Entity> made = panel.tool().mapEntity(fixture.project.document);
    REQUIRE(made.has_value());
    CHECK(made != std::optional<ecs::Entity>(fixture.project.map));
    CHECK(fixture.project.document.isSelected(panel.tool().map()));
    CHECK(frames.textOf(panel.statusText()) ==
          "Give the Tilemap Renderer a tileset: drop a .ttileset on it.");
}
