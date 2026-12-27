// The Camera tab (#1032): the game's camera of the scene, edited as the Inspector edits it and undone the
// same way, the selection's camera when one is selected, and the editor camera's speeds and whole pixels,
// which the viewport follows.

#include <teserra/editor/panels/camera.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <span>
#include <string_view>

using namespace teserra;
using namespace teserra::editor;
using Catch::Approx;
using teserra::editor::test::undo;
using teserra::editor::test::WindowFrames;

namespace {

// Two cameras of the game, the second drawn first, and an entity that is not a camera.
constexpr std::string_view kCameras = R"({"version": 1, "entities": [
    {"id": "1", "components": {"Name": {"value": "Overview"}, "Transform": {}, "Camera": {"order": 5}}},
    {"id": "2", "components": {"Name": {"value": "Player view"}, "Transform": {}, "Camera": {"order": 1},
                               "CameraFollow": {"smoothTime": 0.5}}},
    {"id": "3", "components": {"Name": {"value": "Crate"}, "Transform": {}}}]})";

struct CameraTab {
    CameraTab() {
        REQUIRE(document.open(kCameras, "assets://levels/cameras.tscene").has_value());
        auto made = std::make_unique<CameraPanel>();
        panel = made.get();
        window.addPanel(std::move(made));
        frames.build(window, document);
    }

    scene::Scene edited{"Edited"};
    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema};
    WindowFrames frames;
    EditorWindow window;
    CameraPanel* panel = nullptr;
};

} // namespace

TEST_CASE("sceneCamera: the selected camera, else the game's camera drawn first", "[editor][camera]") {
    CameraTab fixture;
    Document& document = fixture.document;
    REQUIRE(sceneCamera(document).size() == 1);
    CHECK(document.idOf(sceneCamera(document).front()) == 2);
    const ecs::Entity overview = document.entity(1);
    document.select(std::span<const ecs::Entity>(&overview, 1));
    CHECK(document.idOf(sceneCamera(document).front()) == 1);
    const ecs::Entity crate = document.entity(3);
    document.select(std::span<const ecs::Entity>(&crate, 1)); // not a camera: the game's again
    CHECK(document.idOf(sceneCamera(document).front()) == 2);

    scene::Scene empty{"Empty"};
    Document none{empty, fixture.schema};
    CHECK(sceneCamera(none).empty());
}

TEST_CASE("CameraPanel: the scene's camera, edited and undone as in the Inspector",
          "[editor][camera][window]") {
    CameraTab fixture;
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.document;
    InspectorPanel& rows = fixture.panel->sceneRows();
    const ecs::Entity view = document.entity(2);
    // Only the camera's own components, and no name field.
    REQUIRE(frames.shows(rows.header("Camera")));
    CHECK(frames.shows(rows.header("CameraFollow")));
    CHECK(rows.header("Transform").isNull());
    CHECK(rows.nameField().isNull());
    CHECK(rows.addItem("CameraLimits") != ecs::Entity{});
    CHECK(rows.addItem("SpriteRenderer").isNull());

    frames.click(rows.widget("CameraFollow", "smoothTime"));
    frames.retype("0.25");
    CHECK(document.world().get<scene::CameraFollow>(view).smoothTime == Approx(0.25F));
    CHECK(document.history().size() == 1);
    REQUIRE(undo(document));
    frames.settle();
    CHECK(document.world().get<scene::CameraFollow>(view).smoothTime == Approx(0.5F));

    // Selecting the other camera shows it.
    const ecs::Entity overview = document.entity(1);
    document.select(std::span<const ecs::Entity>(&overview, 1));
    frames.settle();
    CHECK(rows.header("CameraFollow").isNull());
    const ecs::Entity order = rows.widget("Camera", "order");
    REQUIRE(frames.shows(order));
    CHECK(frames.scene.world().get<scene::UiNumberField>(order).value == 5.0);
}

TEST_CASE("CameraPanel: the editor camera's speeds and whole pixels, which the viewport follows",
          "[editor][camera][window]") {
    CameraTab fixture;
    WindowFrames& frames = fixture.frames;
    CameraPanel& panel = *fixture.panel;
    const ViewSettings& settings = frames.scene.world().resource<ViewSettings>();
    CHECK(settings.panSpeed == 1.0F);
    frames.click(panel.panSpeedField());
    frames.retype("2.5");
    CHECK(settings.panSpeed == Approx(2.5F));
    frames.click(panel.zoomSpeedField());
    frames.retype("40"); // past the fastest: kept to it
    CHECK(settings.zoomSpeed == Approx(ViewSettings::kMaxSpeed));
    frames.click(panel.wholePixelsCheck());
    CHECK(settings.wholePixels);
    CHECK(fixture.document.history().size() == 0); // the editor's, not the scene's

    // A view on whole pixels: 10 units over 100 pixels puts the center on tenths.
    const ViewCamera camera{.center = {0.123F, -0.456F}, .height = 10.0F};
    const ViewCamera snapped = camera.onWholePixels({200.0F, 100.0F});
    CHECK(snapped.center.x == Approx(0.1F));
    CHECK(snapped.center.y == Approx(-0.5F));
    CHECK(camera.onWholePixels({0.0F, 0.0F}).center == camera.center);
}
