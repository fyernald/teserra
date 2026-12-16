// The UI contrast window (#771): lists the UI texts of the active scene that are hard to read, draws with and
// without an inspector, and selects an entity there.

#include <teserra/debug_ui/ui_contrast_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

using namespace teserra;
using namespace teserra::debugui;

namespace {

Color grey(f32 value) {
    return {.r = value, .g = value, .b = value, .a = 1.0F};
}

ecs::Entity addText(scene::Scene& level, Color color, std::string words) {
    ecs::World& world = level.world();
    const ecs::Entity entity = world.create();
    world.add<scene::UiRect>(entity);
    world.add<scene::Text>(entity, scene::Text{.text = std::move(words), .size = 18.0F, .color = color});
    return entity;
}

} // namespace

TEST_CASE("UiContrastWindow: lists the failing texts of the active scene and selects one in the inspector",
          "[debug_ui][ui_contrast]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    scene::SceneManager scenes;
    scene::Scene& level = scenes.create("level");
    scenes.create("other");
    scenes.beginFrame(); // no active scene yet
    UiContrastWindow window;
    const auto drawFrames = [&](EntityInspector* inspector) {
        for (int frame = 0; frame < 2; ++frame) { // ImGui draws a window's content from its second frame on
            debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
            ImGui::Begin("UI contrast");
            window.draw(scenes, inspector);
            ImGui::End();
            debugUi->endFrame();
        }
    };
    drawFrames(nullptr);
    CHECK(debugUi->drawData()->TotalVtxCount > 0); // "No active scene."

    scenes.switchTo(level);
    scenes.beginFrame();
    // The clear color is the background of a text on no sprite: a light grey one.
    const ecs::Entity camera = level.world().create();
    level.world().add<scene::Camera>(camera, scene::Camera{.clearColor = grey(0.9F)});
    addText(level, grey(0.0F), "readable");
    drawFrames(nullptr);
    const int allFine = debugUi->drawData()->TotalVtxCount;
    CHECK(allFine > 0); // "Every UI text has enough contrast"

    const ecs::Entity faint = addText(level, grey(0.95F), "hard to read\nsecond line");
    EntityInspector inspector;
    inspector.select(level, faint);
    drawFrames(&inspector);
    CHECK(debugUi->drawData()->TotalVtxCount > allFine); // a table with a row
    CHECK(inspector.selectedEntity() == faint);          // drawing leaves the selection as it was

    // The options of the window decide what is a problem: with a limit of 1 nothing is.
    window.options = {.normal = 1.0F, .large = 1.0F};
    drawFrames(&inspector);
    CHECK(debugUi->drawData()->TotalVtxCount > 0);

    // The selected entity destroyed between frames: the window clears it in the inspector.
    level.world().destroy(faint);
    drawFrames(&inspector);
    CHECK(inspector.selectedScene() == nullptr);
}
