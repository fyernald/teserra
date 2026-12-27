// The asset browser (#1023): the files of a project by kind, searched and filtered, read again when they
// change, and dragged into the viewport to place a sprite or an instance of a prefab.

#include <teserra/editor/panels/assets.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/editor/asset_browser.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/inspector.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::WindowFrames;

namespace {

constexpr std::string_view kCrate = R"({
  "version": 1,
  "root": "1",
  "entities": [
    {"id": "1", "components": {"Name": {"value": "Crate"}, "Transform": {}}},
    {"id": "2", "components": {"Name": {"value": "Lid"}, "Transform": {"position": [0, 1, 0]},
                               "Parent": {"entity": "1"}}}
  ]
})";

// A project: pictures, a prefab, a scene, a sound and a folder of levels, under /game/assets.
struct Project {
    Project() {
        files.addTextFile("/game/assets/hero.png", "not really a picture");
        files.addTextFile("/game/assets/crate.tprefab", kCrate);
        files.addTextFile("/game/assets/jump.wav", "bytes");
        files.addTextFile("/game/assets/notes.txt", "text");
        files.addTextFile("/game/assets/.hidden", "x");
        files.addTextFile("/game/assets/levels/cave.tscene", "{}");
        files.addDirectory("/game/assets/levels/empty");
        REQUIRE(mounts.mount("assets", "/game/assets"));
        scene::registerSceneAssetLoaders(registry);
    }

    [[nodiscard]] std::vector<std::string> names() const {
        std::vector<std::string> shown;
        for (const AssetEntry& entry : browser.entries()) {
            shown.push_back(entry.name);
        }
        return shown;
    }

    teserra::test::MemoryFileSystem files{"/game"};
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    AssetBrowser browser{files, "/game/assets"};
};

} // namespace

TEST_CASE("assetKind: what a file is by its extension, in any case", "[editor][assets]") {
    CHECK(assetKind("hero.png") == AssetKind::Picture);
    CHECK(assetKind("HERO.PNG") == AssetKind::Picture);
    CHECK(assetKind("walk.aseprite") == AssetKind::Picture);
    CHECK(assetKind("crate.tprefab") == AssetKind::Prefab);
    CHECK(assetKind("cave.tscene") == AssetKind::Scene);
    CHECK(assetKind("jump.ogg") == AssetKind::Sound);
    CHECK(assetKind("roboto.ttf") == AssetKind::Font);
    CHECK(assetKind("enemy.tfsm") == AssetKind::Animation);
    CHECK(assetKind("world.tmj") == AssetKind::Tilemap);
    CHECK(assetKind("notes.txt") == AssetKind::Other);
    CHECK(assetKind("png") == AssetKind::Other);
    CHECK(assetKind(".png") == AssetKind::Other);
    CHECK(assetKindName(AssetKind::Picture) == "Pictures");
}

TEST_CASE("AssetBrowser: the folders first and the files by name, as virtual paths, in and out of folders",
          "[editor][assets]") {
    Project project;
    AssetBrowser& browser = project.browser;
    REQUIRE(browser.open("").has_value());
    CHECK(project.names() == std::vector<std::string>{"levels", "crate.tprefab", "hero.png", "jump.wav",
                                                      "notes.txt"}); // no hidden file
    CHECK(browser.entries()[0].kind == AssetKind::Folder);
    CHECK(browser.entries()[2].path == "assets://hero.png");
    CHECK(browser.folderPath() == "assets://");

    REQUIRE(browser.enter("levels").has_value());
    CHECK(browser.folder() == "levels");
    CHECK(project.names() == std::vector<std::string>{"empty", "cave.tscene"});
    CHECK(browser.entries()[1].path == "assets://levels/cave.tscene");
    REQUIRE(browser.enter("empty").has_value());
    CHECK(browser.entries().empty());
    REQUIRE(browser.up().has_value());
    REQUIRE(browser.up().has_value());
    CHECK(browser.folder().empty());
    REQUIRE(browser.up().has_value()); // nothing above the top
    CHECK(browser.folder().empty());
    CHECK_FALSE(browser.enter("missing").has_value());
    CHECK(browser.folder().empty()); // left as it was

    // The search and the filter: folders stay, to go into.
    const AssetKind pictures = AssetKind::Picture;
    const auto shown = [&](std::string_view search, const AssetKind* kind) {
        usize count = 0;
        for (const AssetEntry& entry : browser.entries()) {
            count += assetShows(entry, search, kind) ? 1U : 0U;
        }
        return count;
    };
    CHECK(shown("", nullptr) == 5);
    CHECK(shown("HERO", nullptr) == 1);
    CHECK(shown("", &pictures) == 2); // the folder and the picture
    CHECK(shown("zzz", &pictures) == 0);
}

TEST_CASE("AssetBrowser: refresh sees files added, written and removed", "[editor][assets]") {
    Project project;
    AssetBrowser& browser = project.browser;
    REQUIRE(browser.open("").has_value());
    const Result<bool> same = browser.refresh();
    REQUIRE(same.has_value());
    CHECK_FALSE(same.value_or(true));

    project.files.addTextFile("/game/assets/coin.png", "new");
    CHECK(browser.refresh().value_or(false));
    CHECK(std::ranges::count(project.names(), std::string("coin.png")) == 1);
    project.files.addTextFile("/game/assets/coin.png", "written again");
    CHECK(browser.refresh().value_or(false));
    REQUIRE(project.files.removeFile("/game/assets/coin.png").has_value());
    CHECK(browser.refresh().value_or(false));
    CHECK(std::ranges::count(project.names(), std::string("coin.png")) == 0);
}

TEST_CASE("placeSprite and placePrefab: the asset at a point of the world, one step to undo",
          "[editor][assets]") {
    Project project;
    scene::Scene edited{"Edited"};
    const scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document(edited, schema, {.assets = &project.registry});
    const usize before = document.world().entityCount();

    const Result<ecs::Entity> sprite = placeSprite(document, "assets://hero.png", {2.0F, 3.0F});
    REQUIRE(sprite.has_value());
    const ecs::Entity hero = sprite.value_or(ecs::Entity{});
    CHECK(document.world().get<scene::Name>(hero).value == "hero");
    CHECK(document.world().get<scene::Transform>(hero).position == Vec3{2.0F, 3.0F, 0.0F});
    CHECK(document.world().has<scene::SpriteRenderer>(hero));
    CHECK(document.isSelected(document.idOf(hero)));
    CHECK(document.undoLabel() == "Place sprite");

    const Result<ecs::Entity> prefab = placePrefab(document, "assets://crate.tprefab", {-1.0F, 0.5F});
    REQUIRE(prefab.has_value());
    const ecs::Entity crate = prefab.value_or(ecs::Entity{});
    CHECK(document.world().has<scene::PrefabInstance>(crate));
    CHECK(document.world().get<scene::Transform>(crate).position.x == -1.0F);
    CHECK(document.world().entityCount() == before + 3); // the sprite, and the crate with its lid
    REQUIRE(teserra::editor::test::undo(document));
    REQUIRE(teserra::editor::test::undo(document));
    CHECK(document.world().entityCount() == before);

    CHECK_FALSE(placePrefab(document, "assets://missing.tprefab", {}).has_value());
    RoomDocument room; // no registry
    CHECK_FALSE(placeSprite(room.document, "assets://hero.png", {}).has_value());
}

namespace {

// The editor's window over a scene of the project, with the assets of the project.
struct ProjectWindow {
    ProjectWindow() {
        addStandardActions(window, document);
        window.addPanel(std::make_unique<ViewportPanel>());
        window.addPanel(std::make_unique<InspectorPanel>());
        auto panel =
            std::make_unique<AssetsPanel>(AssetBrowser(project.files, "/game/assets"), &project.registry);
        assets = panel.get();
        window.addPanel(std::move(panel));
        frames.build(window, document);
        viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
        REQUIRE(viewport != nullptr);
    }

    Project project;
    scene::Scene edited{"Edited"};
    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema, {.assets = &project.registry}};
    WindowFrames frames;
    EditorWindow window;
    AssetsPanel* assets = nullptr;
    ViewportPanel* viewport = nullptr;
};

} // namespace

TEST_CASE("AssetsPanel: tiles of the folder, searched, filtered, and a folder opened with a double click",
          "[editor][assets][window]") {
    ProjectWindow fixture;
    WindowFrames& frames = fixture.frames;
    AssetsPanel& panel = *fixture.assets;
    frames.settle();
    REQUIRE(panel.browser() != nullptr);
    CHECK(panel.shownTiles() == 5);
    const AssetsPanel::Tile* hero = panel.tileOf("hero.png");
    REQUIRE(hero != nullptr);
    CHECK(frames.shows(hero->entity));
    CHECK(frames.textOf(hero->name) == "hero.png");
    CHECK(frames.shows(hero->preview)); // a picture shows its own texture
    const AssetsPanel::Tile* sound = panel.tileOf("jump.wav");
    REQUIRE(sound != nullptr);
    CHECK(frames.shows(sound->icon));
    CHECK_FALSE(frames.shows(sound->preview));

    frames.click(panel.searchField());
    frames.type("hero");
    frames.settle();
    CHECK(panel.shownTiles() == 1);
    frames.holding(platform::Key::LeftControl, [&] { frames.key(platform::Key::A); });
    frames.key(platform::Key::Backspace);
    frames.settle();
    CHECK(panel.shownTiles() == 5);
    frames.click(panel.filterButton(AssetKind::Sound));
    CHECK(panel.shownTiles() == 2); // the folder and the sound
    frames.click(panel.filterButton(std::nullopt));
    CHECK(panel.shownTiles() == 5);

    // A double click goes into a folder, the button back up.
    const AssetsPanel::Tile* levels = panel.tileOf("levels");
    REQUIRE(levels != nullptr);
    frames.click(levels->entity);
    frames.click(levels->entity);
    CHECK(panel.browser()->folder() == "levels");
    CHECK(panel.tileOf("cave.tscene") != nullptr);
    frames.click(panel.upButton());
    CHECK(panel.browser()->folder().empty());

    // A file written on disk shows without anything done.
    fixture.project.files.addTextFile("/game/assets/coin.png", "new");
    for (u32 frame = 0; frame <= AssetsPanel::kRefreshFrames; ++frame) {
        frames.frame();
    }
    CHECK(panel.tileOf("coin.png") != nullptr);
}

TEST_CASE("AssetsPanel: a picture and a prefab dragged into the viewport are placed where they are let go",
          "[editor][assets][window]") {
    ProjectWindow fixture;
    WindowFrames& frames = fixture.frames;
    AssetsPanel& panel = *fixture.assets;
    ViewportPanel& viewport = *fixture.viewport;
    viewport.snapping().enabled = false;
    frames.settle();
    const usize before = fixture.document.world().entityCount();
    const Rect view = viewport.viewRect();
    const Vec2 middle = view.position + (view.size * 0.5F); // in window positions, y down

    const AssetsPanel::Tile* hero = panel.tileOf("hero.png");
    REQUIRE(hero != nullptr);
    frames.drag(hero->entity, WindowFrames::toWindow(middle)); // to the UI point there
    REQUIRE(fixture.document.world().entityCount() == before + 1);
    const std::vector<ecs::Entity> selected = fixture.document.selectedEntities();
    REQUIRE(selected.size() == 1);
    const Vec3 at = fixture.document.world().get<scene::Transform>(selected[0]).position;
    const Vec2 expected = viewport.camera().toWorld(middle - view.position, view.size);
    CHECK(at.x == Catch::Approx(expected.x).margin(0.05F));
    CHECK(at.y == Catch::Approx(expected.y).margin(0.05F));
    CHECK(fixture.document.world().has<scene::SpriteRenderer>(selected[0]));

    const AssetsPanel::Tile* crate = panel.tileOf("crate.tprefab");
    REQUIRE(crate != nullptr);
    frames.drag(crate->entity, WindowFrames::toWindow(middle + Vec2{40.0F, 0.0F}));
    CHECK(fixture.document.world().entityCount() == before + 3);
    CHECK(fixture.document.undoLabel() == "Place prefab");

    // A sound has no place in the scene.
    const AssetsPanel::Tile* sound = panel.tileOf("jump.wav");
    REQUIRE(sound != nullptr);
    frames.drag(sound->entity, WindowFrames::toWindow(middle));
    CHECK(fixture.document.world().entityCount() == before + 3);
}

TEST_CASE(
    "AssetsPanel: a folder of 1,000 files opens at once, with the tiles that fit and a word for the rest",
    "[editor][assets][window]") {
    ProjectWindow fixture;
    for (int index = 0; index < 1000; ++index) {
        fixture.project.files.addTextFile(std::format("/game/assets/big/tile_{:04}.png", index), "x");
    }
    WindowFrames& frames = fixture.frames;
    AssetsPanel& panel = *fixture.assets;
    for (u32 frame = 0; frame <= AssetsPanel::kRefreshFrames; ++frame) {
        frames.frame(); // the new folder shows
    }
    const AssetsPanel::Tile* big = panel.tileOf("big");
    REQUIRE(big != nullptr);
    const auto start = std::chrono::steady_clock::now();
    frames.click(big->entity);
    frames.click(big->entity);
    const auto seconds = std::chrono::duration<f64>(std::chrono::steady_clock::now() - start).count();
    REQUIRE(panel.browser()->entries().size() == 1000);
    CHECK(panel.shownTiles() == AssetsPanel::kMaxTiles);
    CHECK(frames.textOf(panel.moreText()) ==
          std::format("{} more. Search to find them.", 1000 - AssetsPanel::kMaxTiles));
    INFO(seconds);
    CHECK(seconds < 2.0); // both clicks with their frames, in a debug build

    frames.click(panel.searchField());
    frames.type("0999");
    frames.settle();
    CHECK(panel.shownTiles() == 1);
}

TEST_CASE(
    "InspectorPanel: an asset member shows its path, and takes a file of its kind dropped from the assets",
    "[editor][assets][window]") {
    ProjectWindow fixture;
    WindowFrames& frames = fixture.frames;
    fixture.project.files.addTextFile("/game/assets/coin.png", "x");
    const Result<ecs::Entity> placed = placeSprite(fixture.document, "assets://hero.png", {});
    REQUIRE(placed.has_value());
    for (u32 frame = 0; frame <= AssetsPanel::kRefreshFrames; ++frame) {
        frames.frame();
    }
    auto* inspector = dynamic_cast<InspectorPanel*>(fixture.window.findPanel("Inspector"));
    REQUIRE(inspector != nullptr);
    const ecs::Entity texture = inspector->assetField("SpriteRenderer", "texture");
    REQUIRE_FALSE(texture.isNull());
    const auto shownPath = [&] {
        return frames.textOf(frames.scene.world().get<scene::Children>(texture).entities.front());
    };
    CHECK(shownPath() == "assets://hero.png");

    // A picture sets it, as one step to undo; a sound is not taken.
    const AssetsPanel::Tile* coin = fixture.assets->tileOf("coin.png");
    REQUIRE(coin != nullptr);
    frames.drag(coin->entity, frames.rectOf(texture).position + Vec2{10.0F, 10.0F});
    CHECK(shownPath() == "assets://coin.png");
    CHECK(fixture.document.undoLabel() == "Set SpriteRenderer texture");
    const AssetsPanel::Tile* sound = fixture.assets->tileOf("jump.wav");
    REQUIRE(sound != nullptr);
    frames.drag(sound->entity, frames.rectOf(texture).position + Vec2{10.0F, 10.0F});
    CHECK(shownPath() == "assets://coin.png");
    REQUIRE(teserra::editor::test::undo(fixture.document));
    frames.settle();
    CHECK(shownPath() == "assets://hero.png");
}
