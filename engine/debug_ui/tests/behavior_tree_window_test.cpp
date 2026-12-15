// The Behavior trees window (#686): every agent of a scene with how its last tick ended and the action that
// runs, the text of a node and of a blackboard value, and the window draws the scenes with the selected
// agent's tree and blackboard.

#include <teserra/debug_ui/behavior_tree_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/behavior_tree.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;
using scene::BehaviorTree;
using scene::BehaviorTreeBuilder;
using scene::BehaviorTreeDef;
using scene::BtContext;
using scene::BtStatus;

namespace {

enum Key : u8 {
    Near,
    Home
};

BtStatus chase(BtContext&) {
    return BtStatus::Running;
}
BtStatus patrol(BtContext&) {
    return BtStatus::Running;
}
f32 alwaysOne(const BtContext&) {
    return 1.0F;
}
bool playerNear(const BtContext& context) {
    return context.blackboard.getOr<bool>(Near, false);
}

// A guard: chase the player when near (reactive, so it is asked every tick), otherwise patrol.
std::shared_ptr<const BehaviorTreeDef> guardDef() {
    BehaviorTreeBuilder b;
    const u32 root = b.reactiveSelector(
        {b.reactiveSequence({b.condition(playerNear, "playerNear"), b.action(chase, "chase")}),
         b.action(patrol, "patrol")});
    return std::make_shared<BehaviorTreeDef>(b.build(root));
}

void addTreeSystem(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "behavior_trees", scene::behaviorTreeSystem)
        .writes<BehaviorTree>()
        .readsResource<scene::Time>();
}

// Runs the trees of `level` for one Update of `seconds`.
void step(scene::Scene& level, f32 seconds = 0.1F) {
    level.time().advance(seconds, 0.02F);
    level.run(ecs::Phase::Update);
}

} // namespace

TEST_CASE("collectAgents: the last status, the running action and the running nodes of every agent",
          "[debug_ui][behavior_trees]") {
    scene::Scene level("level");
    addTreeSystem(level);
    ecs::World& world = level.world();
    const ecs::Entity guard = world.create();
    world.add<BehaviorTree>(guard, BehaviorTree{guardDef()});
    const ecs::Entity bare = world.create();
    world.add<BehaviorTree>(bare); // no tree

    std::vector<AgentRow> rows;
    collectAgents(world, rows);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].entity == guard);
    CHECK(rows[0].status == BtStatus::Failure); // not ticked yet
    CHECK(rows[0].running == 0);
    CHECK(rows[0].action.empty());

    step(level);
    collectAgents(world, rows); // the rows are replaced, not added to
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].status == BtStatus::Running);
    CHECK(rows[0].running == 2); // the root and patrol
    CHECK(rows[0].action == "patrol");
    CHECK(rows[1].entity == bare);
    CHECK(rows[1].running == 0);
    CHECK(rows[1].action.empty());

    world.get<BehaviorTree>(guard).blackboard().set(Near, true);
    step(level);
    collectAgents(world, rows);
    CHECK(rows[0].running == 3); // the root, the sequence and chase
    CHECK(rows[0].action == "chase");
}

TEST_CASE("describeNode: the type of a node and what it needs, a leaf with its name",
          "[debug_ui][behavior_trees]") {
    BehaviorTreeBuilder b;
    const u32 named = b.action(chase, "chase");
    const u32 unnamed = b.action(patrol);
    const u32 test = b.condition(playerNear, "playerNear");
    const u32 wait = b.wait(2.5F);
    const u32 inverted = b.inverter(test);
    const u32 forever = b.repeater(named);
    const u32 thrice = b.repeater(named, 3);
    const u32 cooling = b.cooldown(named, 2.0F);
    const u32 all = b.parallel({named, unnamed});
    const u32 any = b.parallel({named, unnamed}, scene::BtParallelPolicy::AnySucceeds);
    const u32 choice = b.utility({{.score = alwaysOne, .node = named}});
    const u32 sequence = b.sequence({wait});
    const u32 selector = b.selector({sequence});
    const u32 reactiveSequence = b.reactiveSequence({selector});
    const u32 root = b.reactiveSelector({reactiveSequence});
    const BehaviorTreeDef def = b.build(root);

    CHECK(describeNode(def, named) == "Action: chase");
    CHECK(describeNode(def, unnamed) == "Action");
    CHECK(describeNode(def, test) == "Condition: playerNear");
    CHECK(describeNode(def, wait) == "Wait 2.5 s");
    CHECK(describeNode(def, inverted) == "Inverter");
    CHECK(describeNode(def, forever) == "Repeater (for ever)");
    CHECK(describeNode(def, thrice) == "Repeater x3");
    CHECK(describeNode(def, cooling) == "Cooldown 2 s");
    CHECK(describeNode(def, all) == "Parallel (all succeed)");
    CHECK(describeNode(def, any) == "Parallel (any succeeds)");
    CHECK(describeNode(def, choice) == "Utility");
    CHECK(describeNode(def, sequence) == "Sequence");
    CHECK(describeNode(def, selector) == "Selector");
    CHECK(describeNode(def, reactiveSequence) == "Reactive sequence");
    CHECK(describeNode(def, root) == "Reactive selector");
    CHECK(describeNode(def, 9999).empty()); // not a node
}

TEST_CASE("describeValue: every kind of blackboard value as text", "[debug_ui][behavior_trees]") {
    CHECK(describeValue(true) == "true");
    CHECK(describeValue(false) == "false");
    CHECK(describeValue(-42) == "-42");
    CHECK(describeValue(1.5F) == "1.5");
    CHECK(describeValue(Vec2{1.0F, -2.5F}) == "(1, -2.5)");
    CHECK_FALSE(describeValue(ecs::Entity{}).empty());
}

TEST_CASE("BehaviorTreeWindow: draws every scene, and the tree and blackboard of the selected agent",
          "[debug_ui][behavior_trees]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    scene::SceneManager scenes;
    scene::Scene& level = scenes.create("level");
    scenes.create("menu"); // no agents
    scenes.switchTo(level);
    scenes.beginFrame();
    addTreeSystem(level);
    ecs::World& world = level.world();
    const ecs::Entity guard = world.create();
    world.add<BehaviorTree>(guard, BehaviorTree{guardDef()});
    world.get<BehaviorTree>(guard).blackboard().set(Near, true);
    world.get<BehaviorTree>(guard).blackboard().set(Home, Vec2{3.0F, 4.0F});
    step(level);
    const ecs::Entity bare = world.create();
    world.add<BehaviorTree>(bare); // an agent without a tree can be selected too

    BehaviorTreeWindow window;
    EntityInspector inspector;
    // Two frames: ImGui draws a window's content from its second frame on.
    const auto drawFrame = [&](EntityInspector* with) {
        for (int frame = 0; frame < 2; ++frame) {
            debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
            ImGui::Begin("Behavior trees");
            window.draw(scenes, with);
            ImGui::End();
            debugUi->endFrame();
        }
    };
    drawFrame(nullptr); // without an inspector
    const int tableOnly = debugUi->drawData()->TotalVtxCount;
    CHECK(tableOnly > 0);

    inspector.select(level, guard);
    drawFrame(&inspector);
    // The selected agent adds its tree and its blackboard to the table.
    CHECK(debugUi->drawData()->TotalVtxCount > tableOnly);
    CHECK(inspector.selectedEntity() == guard); // drawing leaves the selection as it was

    inspector.select(level, bare);
    drawFrame(&inspector);
    CHECK(debugUi->drawData()->TotalVtxCount > 0);

    // The selected entity destroyed between frames: the window clears it in the inspector.
    world.destroy(bare);
    drawFrame(&inspector);
    CHECK(inspector.selectedScene() == nullptr);
}
