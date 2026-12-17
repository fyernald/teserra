// Behavior trees from JSON (#681): the tree is data a designer edits, the leaves are functions the game names
// in a registry.

#include <teserra/scene/behavior_tree_file.hpp>

#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

enum Key : u8 {
    Near,
    Health
};

std::vector<std::string> gLog;

BtStatus chase(BtContext&) {
    gLog.emplace_back("chase");
    return BtStatus::Running;
}
BtStatus patrol(BtContext&) {
    gLog.emplace_back("patrol");
    return BtStatus::Running;
}
BtStatus shout(BtContext&) {
    gLog.emplace_back("shout");
    return BtStatus::Success;
}
BtStatus heal(BtContext&) {
    gLog.emplace_back("heal");
    return BtStatus::Running;
}
bool playerNear(const BtContext& context) {
    return context.blackboard.getOr<bool>(Near, false);
}
f32 wantsToHeal(const BtContext& context) {
    return 1.0F - context.blackboard.getOr<f32>(Health, 1.0F);
}

BehaviorRegistry registry() {
    BehaviorRegistry result;
    result.addAction("chase", chase);
    result.addAction("patrol", patrol);
    result.addAction("shout", shout);
    result.addAction("heal", heal);
    result.addCondition("playerNear", playerNear);
    result.addScore("wantsToHeal", wantsToHeal);
    return result;
}

constexpr std::string_view kGuard = R"({"version": 1, "root": {"type": "reactiveSelector", "children": [
  {"type": "reactiveSequence", "children": [
      {"type": "condition", "name": "playerNear"},
      {"type": "action", "name": "chase"}]},
  {"type": "cooldown", "seconds": 1.5, "child": {"type": "action", "name": "shout"}},
  {"type": "action", "name": "patrol"}]}})";

struct Level {
    Level() {
        gLog.clear();
        scene.systems()
            .add(ecs::Phase::Update, "behavior_trees", behaviorTreeSystem)
            .writes<BehaviorTree>()
            .readsResource<Time>();
    }
    ecs::Entity agent(BehaviorTreeDef def) {
        const ecs::Entity entity = scene.spawn();
        scene.add<BehaviorTree>(entity, BehaviorTree{std::make_shared<BehaviorTreeDef>(std::move(def))});
        return entity;
    }
    void tick(f32 seconds = 0.1F) {
        gLog.clear();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
    }
    Scene scene{"trees"};
};

} // namespace

TEST_CASE("parseBehaviorTree: a guard from a file runs like one built in code",
          "[scene][behavior_tree][json]") {
    Result<BehaviorTreeDef> def = parseBehaviorTree(kGuard, registry());
    REQUIRE(def.has_value());
    CHECK(def->nodeCount() == 7);
    Level level;
    const ecs::Entity guard = level.agent(std::move(*def));
    level.tick(0.1F);
    CHECK(gLog == std::vector<std::string>{"shout"}); // not near: shout, then the cooldown
    level.tick(0.1F);
    CHECK(gLog == std::vector<std::string>{"patrol"}); // cooling down
    level.scene.world().get<BehaviorTree>(guard).blackboard().set(Near, true);
    level.tick(0.1F);
    CHECK(gLog == std::vector<std::string>{"chase"}); // reactive: the player came near
    level.scene.world().get<BehaviorTree>(guard).blackboard().set(Near, false);
    level.tick(2.0F); // the cooldown is over
    CHECK(gLog == std::vector<std::string>{"shout"});
}

TEST_CASE("parseBehaviorTree: the leaves keep the names of the file", "[scene][behavior_tree][json]") {
    const Result<BehaviorTreeDef> def = parseBehaviorTree(kGuard, registry());
    REQUIRE(def.has_value());
    std::vector<std::string> names;
    for (u32 node = 0; node < def->nodeCount(); ++node) {
        if (!def->name(node).empty()) {
            names.emplace_back(def->name(node));
        }
    }
    std::ranges::sort(names);
    CHECK(names == std::vector<std::string>{"chase", "patrol", "playerNear", "shout"});
}

TEST_CASE("parseBehaviorTree: parallel, utility, inverter, repeater and wait",
          "[scene][behavior_tree][json]") {
    const Result<BehaviorTreeDef> def =
        parseBehaviorTree(R"({"version": 1, "root": {"type": "sequence", "children": [
        {"type": "wait", "seconds": 0.25},
        {"type": "parallel", "policy": "anySucceeds", "children": [
            {"type": "action", "name": "chase"}, {"type": "action", "name": "shout"}]},
        {"type": "inverter", "child": {"type": "condition", "name": "playerNear"}},
        {"type": "repeater", "count": 2, "child": {"type": "action", "name": "shout"}},
        {"type": "utility", "children": [{"score": "wantsToHeal", "node": {"type": "action", "name": "heal"}}]}]}})",
                          registry());
    REQUIRE(def.has_value());
    const BtNode& root = def->nodes()[def->root()];
    CHECK(root.type == BtNodeType::Sequence);
    CHECK(root.childCount == 5);
    bool sawParallel = false;
    bool sawUtility = false;
    for (const BtNode& node : def->nodes()) {
        sawParallel = sawParallel ||
                      (node.type == BtNodeType::Parallel && node.policy == BtParallelPolicy::AnySucceeds);
        sawUtility = sawUtility || node.type == BtNodeType::Utility;
    }
    CHECK(sawParallel);
    CHECK(sawUtility);
}

TEST_CASE("parseBehaviorTree: a bad file is refused with the path of the node",
          "[scene][behavior_tree][json]") {
    const BehaviorRegistry known = registry();
    const auto message = [&](std::string_view text) {
        const Result<BehaviorTreeDef> def = parseBehaviorTree(text, known);
        return def ? std::string{} : def.error().message;
    };
    CHECK(message("{not json").find("JSON") != std::string::npos);
    CHECK_FALSE(message(R"({"version": 2, "root": {"type": "wait", "seconds": 1}})").empty());
    CHECK_FALSE(message(R"({"version": 1})").empty());
    CHECK(message(R"({"version": 1, "root": {"type": "dance"}})").find("root") != std::string::npos);
    CHECK(message(R"({"version": 1, "root": {"type": "selector", "children": [
        {"type": "action", "name": "chase"}, {"type": "action", "name": "teleport"}]}})")
              .find("root.children[1]") != std::string::npos);
    CHECK(message(R"({"version": 1, "root": {"type": "sequence", "children": []}})").find("children") !=
          std::string::npos);
    CHECK(message(
              R"({"version": 1, "root": {"type": "cooldown", "child": {"type": "action", "name": "chase"}}})")
              .find("seconds") != std::string::npos);
    CHECK(message(R"({"version": 1, "root": {"type": "repeater", "count": 1.5,
        "child": {"type": "action", "name": "chase"}}})")
              .find("whole") != std::string::npos);
    CHECK(
        message(
            R"({"version": 1, "root": {"type": "inverter", "child": {"type": "condition", "name": "nope"}}})")
            .find("root.child") != std::string::npos);
    CHECK(message(R"({"version": 1, "root": {"type": "parallel", "policy": "some", "children": [
        {"type": "action", "name": "chase"}]}})")
              .find("policy") != std::string::npos);
    CHECK(message(R"({"version": 1, "root": {"type": "utility", "children": [
        {"score": "nope", "node": {"type": "action", "name": "heal"}}]}})")
              .find("score") != std::string::npos);
    CHECK_FALSE(message(R"({"version": 1, "root": {"type": "wait", "seconds": -1}})").empty());
    // Nested far too deep.
    std::string deep = R"({"type": "action", "name": "chase"})";
    for (int level = 0; level < 70; ++level) {
        deep.insert(0, R"({"type": "inverter", "child": )");
        deep += "}";
    }
    CHECK(message(R"({"version": 1, "root": )" + deep + "}").find("too deep") != std::string::npos);
}
