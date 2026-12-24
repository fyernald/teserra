// The Physics window (#981): draws scenes with and without bodies, and changes nothing by itself.

#include <teserra/debug_ui/physics_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/physics_debug.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>

#include <memory>

using namespace teserra;
using namespace teserra::debugui;

TEST_CASE("PhysicsWindow: draws every scene, with and without bodies", "[debug_ui][physics]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    scene::SceneManager scenes;
    PhysicsWindow window;
    const auto draw = [&] {
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        ImGui::SetNextWindowSize({400.0F, 500.0F}); // or what it draws is clipped
        ImGui::Begin("Physics");
        window.draw(scenes);
        ImGui::End();
        debugUi->endFrame();
        return debugUi->drawData()->TotalVtxCount;
    };
    draw(); // no scene at all

    scene::Scene& level = scenes.create("level");
    scenes.create("menu");
    scenes.switchTo(level);
    scenes.beginFrame();
    draw(); // a window shows from its second frame
    const int empty = draw();
    CHECK(empty > 0);

    const ecs::Entity crate = level.spawn();
    level.add<scene::Transform>(crate);
    level.add<scene::RigidBody2D>(crate);
    level.add<scene::Collider2D>(crate);
    level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    level.run(ecs::Phase::FixedUpdate);
    REQUIRE(level.world().resource<scene::PhysicsWorld2D>().world() != nullptr);
    // More frames than the graph has places.
    for (int frame = 0; frame < 130; ++frame) {
        draw();
    }
    CHECK(draw() > empty); // the counts and the graph
    CHECK_FALSE(level.world().resource<scene::PhysicsDebug>().enabled);
}
