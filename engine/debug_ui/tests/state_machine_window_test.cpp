// The State machines window (#606): every state machine and animator of a scene with its state and its time,
// a waiting change or a blend marked, and the window draws the scenes and selects an entity in the inspector.

#include <teserra/debug_ui/state_machine_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/state_machine.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;
using Catch::Approx;

namespace {

std::shared_ptr<scene::StateMachineDef> doorDef() {
    auto def = std::make_shared<scene::StateMachineDef>();
    def->addState("Closed");
    def->addState("Open");
    return def;
}

std::shared_ptr<scene::AnimatorDef> heroDef() {
    auto def = std::make_shared<scene::AnimatorDef>();
    static_cast<void>(def->addState("idle", nullptr));
    static_cast<void>(def->addState("run", nullptr));
    return def;
}

// Runs the state machines of `level` for one Update of `seconds`.
void step(scene::Scene& level, f32 seconds) {
    level.time().advance(seconds, 0.02F);
    level.run(ecs::Phase::Update);
}

void addStateMachineSystem(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "state_machines", scene::stateMachineSystem)
        .writes<scene::StateMachine>()
        .readsResource<scene::Time>()
        .sendsEvents<scene::StateChanged>();
}

} // namespace

TEST_CASE("collectMachines: state machines with their state and time, then animators with their clip time",
          "[debug_ui][state_machines]") {
    scene::Scene level("level");
    addStateMachineSystem(level);
    ecs::World& world = level.world();
    const ecs::Entity door = world.create();
    world.add<scene::StateMachine>(door, scene::StateMachine{doorDef()});
    const ecs::Entity hero = world.create();
    world.add<scene::Animator>(hero, scene::Animator{.def = heroDef(), .state = 1});
    scene::AnimationPlayer player;
    player.time = 0.25F;
    player.blendFrom = std::make_shared<const scene::PropertyClip>();
    world.add<scene::AnimationPlayer>(hero, std::move(player));
    const ecs::Entity bare = world.create();
    world.add<scene::Animator>(bare); // no definition and no player

    std::vector<MachineRow> rows;
    collectMachines(world, rows);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].entity == door);
    CHECK(rows[0].kind == MachineKind::StateMachine);
    CHECK(rows[0].state.empty()); // not run yet ...
    CHECK(rows[0].pending);       // ... and about to enter its first state
    CHECK(rows[1].entity == hero);
    CHECK(rows[1].kind == MachineKind::Animator);
    CHECK(rows[1].state == "run");
    CHECK(rows[1].seconds == Approx(0.25F));
    CHECK(rows[1].pending); // blending
    CHECK(rows[2].entity == bare);
    CHECK(rows[2].state.empty());
    CHECK(rows[2].seconds == 0.0F);
    CHECK_FALSE(rows[2].pending);

    step(level, 0.1F);
    step(level, 0.2F);
    world.get<scene::AnimationPlayer>(hero).blendFrom = nullptr;
    collectMachines(world, rows); // the rows are replaced, not added to
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].state == "Closed");
    CHECK(rows[0].seconds == Approx(0.3F)); // the step that entered the state counts
    CHECK_FALSE(rows[0].pending);
    CHECK_FALSE(rows[1].pending);

    world.get<scene::StateMachine>(door).request(1);
    collectMachines(world, rows);
    CHECK(rows[0].pending);
    step(level, 0.1F);
    collectMachines(world, rows);
    CHECK(rows[0].state == "Open");
    CHECK(rows[0].seconds == Approx(0.1F));
}

TEST_CASE("StateMachineWindow: draws every scene's machines, with and without an inspector",
          "[debug_ui][state_machines]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    scene::SceneManager scenes;
    scene::Scene& level = scenes.create("level");
    scenes.create("menu"); // no machines
    scenes.switchTo(level);
    scenes.beginFrame();
    addStateMachineSystem(level);
    ecs::World& world = level.world();
    const ecs::Entity door = world.create();
    world.add<scene::StateMachine>(door, scene::StateMachine{doorDef()});
    step(level, 0.1F);
    const ecs::Entity hero = world.create();
    world.add<scene::Animator>(hero, scene::Animator{.def = heroDef()});

    StateMachineWindow window;
    EntityInspector inspector;
    inspector.select(level, hero);
    for (int frame = 0; frame < 2; ++frame) {
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        ImGui::Begin("State machines");
        window.draw(scenes, frame == 0 ? &inspector : nullptr);
        ImGui::End();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
    CHECK(inspector.selectedEntity() == hero); // drawing leaves the selection as it was

    // The selected entity destroyed between frames: the window clears it in the inspector.
    world.destroy(hero);
    debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
    ImGui::Begin("State machines");
    window.draw(scenes, &inspector);
    ImGui::End();
    debugUi->endFrame();
    CHECK(inspector.selectedScene() == nullptr);
}
