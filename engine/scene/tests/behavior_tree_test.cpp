// Behavior trees (#681): composites, decorators, a blackboard and a utility selector, ticked by one system,
// with plain functions as leaves.

#include <teserra/scene/behavior_tree.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

enum Key : u8 {
    Near,
    Health,
    Point,
    Target
};

std::vector<std::string> gLog;
BtStatus gNext = BtStatus::Success; // what `probe` returns

BtStatus chase(BtContext&) {
    gLog.emplace_back("chase");
    return BtStatus::Running;
}
BtStatus patrol(BtContext&) {
    gLog.emplace_back("patrol");
    return BtStatus::Running;
}
BtStatus probe(BtContext&) {
    gLog.emplace_back("probe");
    return gNext;
}
BtStatus shoot(BtContext&) {
    gLog.emplace_back("shoot");
    return BtStatus::Success;
}
BtStatus failing(BtContext&) {
    gLog.emplace_back("fail");
    return BtStatus::Failure;
}
bool playerNear(const BtContext& context) {
    return context.blackboard.getOr<bool>(Near, false);
}
f32 wantsToHeal(const BtContext& context) {
    return 1.0F - context.blackboard.getOr<f32>(Health, 1.0F);
}
f32 wantsToFight(const BtContext&) {
    return 0.5F;
}
BtStatus heal(BtContext&) {
    gLog.emplace_back("heal");
    return BtStatus::Running;
}
BtStatus fight(BtContext&) {
    gLog.emplace_back("fight");
    return BtStatus::Running;
}

struct Level {
    Level() {
        gLog.clear();
        gNext = BtStatus::Success;
        scene.systems()
            .add(ecs::Phase::Update, "behavior_trees", behaviorTreeSystem)
            .writes<BehaviorTree>()
            .readsResource<Time>();
    }

    ecs::Entity agent(const BehaviorTreeBuilder& builder, u32 root) {
        const ecs::Entity entity = scene.spawn();
        scene.add<BehaviorTree>(entity, BehaviorTree{std::make_shared<BehaviorTreeDef>(builder.build(root))});
        return entity;
    }
    BehaviorTree& tree(ecs::Entity entity) { return scene.world().get<BehaviorTree>(entity); }
    void tick(f32 seconds = 0.1F) {
        gLog.clear();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
    }

    Scene scene{"trees"};
};

} // namespace

TEST_CASE("Blackboard: typed values by key, replaced, erased and bounded", "[scene][behavior_tree]") {
    Blackboard board;
    CHECK(board.set(Near, true));
    CHECK(board.set(Health, 0.5F));
    CHECK(board.set(Point, Vec2{1.0F, 2.0F}));
    CHECK(board.getOr<bool>(Near, false));
    CHECK(board.get<f32>(Health).value_or(0.0F) == 0.5F);
    CHECK(board.get<Vec2>(Point).value_or(Vec2{}) == Vec2{1.0F, 2.0F});
    CHECK_FALSE(board.get<i32>(Health).has_value());  // another type
    CHECK_FALSE(board.get<bool>(Target).has_value()); // not set
    CHECK(board.getOr<i32>(Target, 7) == 7);
    CHECK(board.set(Health, 3)); // replaced, and now an i32
    CHECK(board.get<i32>(Health).value_or(0) == 3);
    CHECK(board.size() == 3);
    board.erase(Near);
    CHECK_FALSE(board.has(Near));
    CHECK(board.size() == 2);
    for (u32 key = 100; board.size() < Blackboard::kMaxEntries; ++key) {
        CHECK(board.set(key, true));
    }
    CHECK_FALSE(board.set(999U, true));  // full
    CHECK(board.set(Point, Vec2{0.0F})); // an existing key still works
    board.clear();
    CHECK(board.size() == 0);
}

TEST_CASE("Blackboard: entries lists what is set, in the order the keys were first set",
          "[scene][behavior_tree]") {
    Blackboard board;
    CHECK(board.entries().empty());
    board.set(Health, 0.5F);
    board.set(Near, true);
    board.set(Health, 3); // replaced: still first
    REQUIRE(board.entries().size() == 2);
    CHECK(board.entries()[0].key == Health);
    CHECK(std::get<i32>(board.entries()[0].value) == 3);
    CHECK(board.entries()[1].key == Near);
    CHECK(std::get<bool>(board.entries()[1].value));
}

TEST_CASE("BehaviorTreeBuilder: an action and a condition keep the name they were given, for a debug view",
          "[scene][behavior_tree]") {
    BehaviorTreeBuilder b;
    const u32 near = b.condition(playerNear, "playerNear");
    const u32 go = b.action(chase, "chase");
    const u32 unnamed = b.action(patrol);
    const u32 root = b.selector({b.sequence({near, go}), unnamed});
    const BehaviorTreeDef def = b.build(root);
    CHECK(def.name(near) == "playerNear");
    CHECK(def.name(go) == "chase");
    CHECK(def.name(unnamed).empty());
    CHECK(def.name(root).empty());
    CHECK(def.name(9999).empty()); // not a node
}

TEST_CASE("BehaviorTree: a selector takes the first child that does not fail, a sequence stops at a failure",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const u32 root =
        b.selector({b.sequence({b.action(failing), b.action(shoot)}), b.action(probe), b.action(chase)});
    const ecs::Entity agent = level.agent(b, root);
    level.tick();
    CHECK(gLog == std::vector<std::string>{"fail", "probe"}); // the sequence failed at its first child
    CHECK(level.tree(agent).lastStatus() == BtStatus::Success);

    gNext = BtStatus::Failure;
    level.tick();
    CHECK(gLog == std::vector<std::string>{"fail", "probe", "chase"});
    CHECK(level.tree(agent).lastStatus() == BtStatus::Running);
}

TEST_CASE("BehaviorTree: a sequence resumes at its running child, a reactive one tests its conditions again",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    // Chase while the player is near, else patrol: the reactive selector re-tests the condition every tick.
    const u32 reactive = b.reactiveSelector(
        {b.reactiveSequence({b.condition(playerNear), b.action(chase)}), b.action(patrol)});
    const ecs::Entity guard = level.agent(b, reactive);
    level.tree(guard).blackboard().set(Near, true);
    level.tick();
    CHECK(gLog == std::vector<std::string>{"chase"});
    level.tree(guard).blackboard().set(Near, false);
    level.tick();
    CHECK(gLog == std::vector<std::string>{"patrol"}); // the chase stopped the moment the player left

    // The plain sequence remembers where it was: `condition` is not tested again while `chase` runs.
    Level other;
    BehaviorTreeBuilder c;
    const u32 plain = c.sequence({c.condition(playerNear), c.action(chase)});
    const ecs::Entity sticky = other.agent(c, plain);
    other.tree(sticky).blackboard().set(Near, true);
    other.tick();
    other.tree(sticky).blackboard().set(Near, false);
    other.tick();
    CHECK(gLog == std::vector<std::string>{"chase"}); // still chasing
}

TEST_CASE("BehaviorTree: wait holds a sequence for its seconds, once", "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const u32 root = b.sequence({b.wait(0.25F), b.action(shoot)});
    const ecs::Entity agent = level.agent(b, root);
    level.tick(0.1F);
    CHECK(gLog.empty());
    CHECK(level.tree(agent).lastStatus() == BtStatus::Running);
    level.tick(0.1F);
    CHECK(gLog.empty());
    level.tick(0.1F); // 0.3 s: the wait ends and the shot goes in the same tick
    CHECK(gLog == std::vector<std::string>{"shoot"});
    CHECK(level.tree(agent).lastStatus() == BtStatus::Success);
    level.tick(0.1F); // and it starts over
    CHECK(gLog.empty());
}

TEST_CASE("BehaviorTree: an inverter flips success and failure", "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const ecs::Entity agent = level.agent(b, b.inverter(b.action(failing)));
    level.tick();
    CHECK(level.tree(agent).lastStatus() == BtStatus::Success);
    BehaviorTreeBuilder c;
    const ecs::Entity other = level.agent(c, c.inverter(c.action(shoot)));
    level.tick();
    CHECK(level.tree(other).lastStatus() == BtStatus::Failure);
}

TEST_CASE("BehaviorTree: a repeater runs its child that many times, and for ever for 0",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const ecs::Entity three = level.agent(b, b.repeater(b.action(shoot), 3));
    level.tick();
    CHECK(level.tree(three).lastStatus() == BtStatus::Running);
    level.tick();
    CHECK(level.tree(three).lastStatus() == BtStatus::Running);
    level.tick();
    CHECK(level.tree(three).lastStatus() == BtStatus::Success); // the third run ends it
    level.tick();
    CHECK(level.tree(three).lastStatus() == BtStatus::Running); // and it counts from the start

    Level forever;
    BehaviorTreeBuilder c;
    const ecs::Entity endless = forever.agent(c, c.repeater(c.action(shoot)));
    for (int i = 0; i < 20; ++i) {
        forever.tick();
        CHECK(forever.tree(endless).lastStatus() == BtStatus::Running);
    }
    // A failing child ends a repeater with Failure.
    Level broken;
    BehaviorTreeBuilder d;
    const ecs::Entity stopped = broken.agent(d, d.repeater(d.action(failing), 3));
    broken.tick();
    CHECK(broken.tree(stopped).lastStatus() == BtStatus::Failure);
}

TEST_CASE("BehaviorTree: a cooldown fails for its seconds after its child ends, by the agent's own time",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    // Shoot, with a cooldown of 1 s, else patrol (reactive, so the cooldown is asked again every tick).
    const u32 root = b.reactiveSelector({b.cooldown(b.action(shoot), 1.0F), b.action(patrol)});
    const ecs::Entity agent = level.agent(b, root);
    level.tick(0.25F);
    CHECK(gLog == std::vector<std::string>{"shoot"});
    level.tick(0.25F);
    CHECK(gLog == std::vector<std::string>{"patrol"}); // cooling down: 0.25 of 1 s
    level.tick(0.5F);
    CHECK(gLog == std::vector<std::string>{"patrol"}); // 0.75
    level.tick(0.5F);
    CHECK(gLog == std::vector<std::string>{"shoot"}); // over
    CHECK(level.tree(agent).time() > 1.49);
}

TEST_CASE("BehaviorTree: a parallel node follows its policy", "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder all;
    const ecs::Entity both = level.agent(all, all.parallel({all.action(shoot), all.action(chase)}));
    level.tick();
    CHECK(level.tree(both).lastStatus() == BtStatus::Running); // shoot done, chase running
    CHECK(gLog == std::vector<std::string>{"shoot", "chase"});
    level.tick();
    CHECK(gLog == std::vector<std::string>{"chase"}); // shoot is not run again while chase goes on

    Level any;
    BehaviorTreeBuilder either;
    const ecs::Entity first = any.agent(
        either, either.parallel({either.action(chase), either.action(shoot)}, BtParallelPolicy::AnySucceeds));
    any.tick();
    CHECK(any.tree(first).lastStatus() == BtStatus::Success);

    Level failed;
    BehaviorTreeBuilder one;
    const ecs::Entity broken = failed.agent(one, one.parallel({one.action(chase), one.action(failing)}));
    failed.tick();
    CHECK(failed.tree(broken).lastStatus() == BtStatus::Failure); // AllSucceed: one failure ends it
}

TEST_CASE("BehaviorTree: a utility node runs the best-scored choice and keeps it while it runs",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const u32 root = b.utility({{wantsToHeal, b.action(heal)}, {wantsToFight, b.action(fight)}});
    const ecs::Entity agent = level.agent(b, root);
    level.tree(agent).blackboard().set(Health, 1.0F); // heal scores 0, fight 0.5
    level.tick();
    CHECK(gLog == std::vector<std::string>{"fight"});
    level.tree(agent).blackboard().set(Health, 0.2F); // heal would score 0.8, but fight is still running
    level.tick();
    CHECK(gLog == std::vector<std::string>{"fight"});

    // A fresh agent picks the best at once.
    const ecs::Entity hurt = level.agent(b, root);
    level.tree(hurt).blackboard().set(Health, 0.2F);
    level.tick();
    CHECK(level.tree(hurt).lastStatus() == BtStatus::Running);
    CHECK(gLog.back() == "heal");

    // Nothing worth doing fails.
    BehaviorTreeBuilder none;
    const u32 idle = none.utility({{+[](const BtContext&) { return 0.0F; }, none.action(heal)}});
    const ecs::Entity bored = level.agent(none, idle);
    level.tick();
    CHECK(level.tree(bored).lastStatus() == BtStatus::Failure);
}

TEST_CASE("BehaviorTree: a branch that is no longer chosen is dropped, not left running",
          "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const u32 root = b.reactiveSelector(
        {b.reactiveSequence({b.condition(playerNear), b.action(chase)}), b.action(patrol)});
    const ecs::Entity guard = level.agent(b, root);
    level.tree(guard).blackboard().set(Near, true);
    level.tick();
    CHECK(level.tree(guard).runningNodes().size() >= 2); // chase and the nodes above it
    level.tree(guard).blackboard().set(Near, false);
    level.tick();
    // Only the patrol branch is running now: the chase and its sequence were dropped.
    const std::vector<u32> running = level.tree(guard).runningNodes();
    CHECK(running.size() == 2); // patrol and the selector
    level.tree(guard).reset();
    CHECK(level.tree(guard).runningNodes().empty());
}

TEST_CASE("BehaviorTree: many agents share one definition and tick independently", "[scene][behavior_tree]") {
    Level level;
    BehaviorTreeBuilder b;
    const u32 root = b.reactiveSelector(
        {b.reactiveSequence({b.condition(playerNear), b.action(chase)}), b.action(patrol)});
    const auto def = std::make_shared<BehaviorTreeDef>(b.build(root));
    constexpr usize kAgents = 500;
    std::vector<ecs::Entity> agents;
    for (usize i = 0; i < kAgents; ++i) {
        const ecs::Entity agent = level.scene.spawn();
        level.scene.add<BehaviorTree>(agent, BehaviorTree{def});
        level.tree(agent).blackboard().set(Near, i % 2 == 0);
        agents.push_back(agent);
    }
    const auto start = std::chrono::steady_clock::now();
    level.tick();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    usize chasing = 0;
    usize patrolling = 0;
    for (const std::string& line : gLog) {
        if (line == "chase") {
            ++chasing;
        } else if (line == "patrol") {
            ++patrolling;
        }
    }
    CHECK(chasing == kAgents / 2);
    CHECK(patrolling == kAgents / 2);
    CHECK(static_cast<usize>(def.use_count()) >= kAgents);
    // Not asserted (a debug build on a busy machine is slow), but a whole frame of 500 agents is far from a
    // frame's budget.
    CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() < 1000);
}

TEST_CASE("BehaviorTree: an agent without a tree fails and a destroyed one is gone",
          "[scene][behavior_tree]") {
    Level level;
    const ecs::Entity bare = level.scene.spawn();
    level.scene.add<BehaviorTree>(bare);
    level.tick();
    CHECK(level.tree(bare).lastStatus() == BtStatus::Failure);
    level.scene.world().destroy(bare);
    level.tick(); // nothing to tick: no call on a dead entity
    CHECK(gLog.empty());
}

namespace {

// An agent that walks ahead at its own pace and steps back past a line: its tasks change only its own Walker.
struct Walker {
    f32 position = 0.0F;
    u32 steps = 0;
};

BtStatus stride(BtContext& context) {
    Walker& walker = *context.system.tryGet<Walker>(context.entity);
    walker.position += context.deltaSeconds * static_cast<f32>(1 + (context.entity.index() % 7));
    ++walker.steps;
    return walker.steps % 3 == 0 ? BtStatus::Success : BtStatus::Running;
}
BtStatus stepBack(BtContext& context) {
    context.system.tryGet<Walker>(context.entity)->position -= 3.0F;
    return BtStatus::Success;
}
bool pastTheLine(const BtContext& context) {
    return context.system.tryGet<const Walker>(context.entity)->position > 4.0F;
}

struct WalkerRun {
    std::vector<Walker> walkers;
    std::vector<BtStatus> statuses;
};

WalkerRun runWalkers(const ecs::Schedule::SystemFunction& system, std::optional<u32> workers) {
    Scene scene{"walkers"};
    std::optional<JobSystem> jobs;
    if (workers) {
        jobs.emplace(JobSystemConfig{.workerThreads = workers});
        scene.systems().setJobSystem(&*jobs);
    }
    scene.systems()
        .add(ecs::Phase::Update, "walkers", system)
        .writes<BehaviorTree>()
        .writes<Walker>()
        .readsResource<Time>();
    BehaviorTreeBuilder b;
    const u32 root = b.reactiveSelector({b.sequence({b.condition(pastTheLine), b.action(stepBack)}),
                                         b.sequence({b.action(stride), b.wait(0.15F)})});
    const auto def = std::make_shared<BehaviorTreeDef>(b.build(root));
    std::vector<ecs::Entity> agents;
    for (usize i = 0; i < 1000; ++i) {
        const ecs::Entity agent = scene.spawn();
        scene.add<Walker>(agent);
        if (i % 10 != 3) { // gaps in the view: entities without a tree
            scene.add<BehaviorTree>(agent, BehaviorTree{def});
        }
        agents.push_back(agent);
    }
    for (int frame = 0; frame < 120; ++frame) {
        scene.time().advance(0.05F, 0.02F);
        scene.run(ecs::Phase::Update);
    }
    WalkerRun run;
    for (const ecs::Entity agent : agents) {
        run.walkers.push_back(scene.world().get<Walker>(agent));
        const BehaviorTree* tree = scene.world().tryGet<BehaviorTree>(agent);
        run.statuses.push_back(tree != nullptr ? tree->lastStatus() : BtStatus::Failure);
    }
    scene.systems().setJobSystem(nullptr);
    return run;
}

} // namespace

TEST_CASE("BehaviorTree: the parallel system ticks every agent as the single-threaded one does",
          "[scene][behavior_tree]") {
    const WalkerRun reference = runWalkers(behaviorTreeSystem, std::nullopt);
    // The walkers moved, stepped back past the line and took different paths.
    CHECK(reference.walkers[0].steps > 10);
    CHECK(reference.walkers[3].steps == 0); // no tree
    CHECK(reference.walkers[1].position != reference.walkers[2].position);

    for (const std::optional<u32> workers :
         {std::optional<u32>{}, std::optional<u32>{0U}, std::optional<u32>{1U}, std::optional<u32>{4U}}) {
        INFO("workers: " << (workers ? std::to_string(*workers) : "no job system"));
        const WalkerRun run = runWalkers(parallelBehaviorTreeSystem, workers);
        REQUIRE(run.walkers.size() == reference.walkers.size());
        usize differences = 0;
        for (usize i = 0; i < run.walkers.size(); ++i) {
            const bool same = run.walkers[i].position == reference.walkers[i].position &&
                              run.walkers[i].steps == reference.walkers[i].steps &&
                              run.statuses[i] == reference.statuses[i];
            differences += same ? 0U : 1U;
        }
        CHECK(differences == 0);
    }
}
