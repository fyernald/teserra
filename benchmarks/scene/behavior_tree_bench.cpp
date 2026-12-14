// Behavior trees (#686): a frame of 500 and 5 000 guards that patrol between two points and chase a player
// they see, ticked by behaviorTreeSystem on one thread and by parallelBehaviorTreeSystem on the job system.
// The guards' tasks change only their own Guard, as the parallel system asks. Run the Release build:
// `teserra_scene_bench "[behavior_tree]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/behavior_tree.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <format>
#include <memory>
#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::scene;

namespace bt_bench {
struct Guard {
    Vec2 position{0.0F};
    Vec2 patrolA{0.0F};
    Vec2 patrolB{0.0F};
    bool towardB = true;
};
} // namespace bt_bench

TESERRA_COMPONENT(bt_bench::Guard, "BtBenchGuard");

namespace {

using bt_bench::Guard;

enum Key : u8 {
    Player
};

constexpr f32 kSpeed = 3.0F;
constexpr f32 kSight = 6.0F;

Guard& guardOf(BtContext& context) {
    return *context.system.tryGet<Guard>(context.entity);
}

bool seesPlayer(const BtContext& context) {
    const Guard& guard = *context.system.tryGet<const Guard>(context.entity);
    const Vec2 player = context.blackboard.getOr<Vec2>(Player, Vec2{1000.0F});
    return math::length(guard.position - player) < kSight;
}

BtStatus moveTo(Guard& guard, Vec2 target, f32 deltaSeconds) {
    const Vec2 offset = target - guard.position;
    const f32 distance = math::length(offset);
    const f32 step = kSpeed * deltaSeconds;
    if (distance <= step) {
        guard.position = target;
        return BtStatus::Success;
    }
    guard.position += offset * (step / distance);
    return BtStatus::Running;
}

BtStatus chase(BtContext& context) {
    const Vec2 player = context.blackboard.getOr<Vec2>(Player, Vec2{0.0F});
    return moveTo(guardOf(context), player, context.deltaSeconds) == BtStatus::Success ? BtStatus::Success
                                                                                       : BtStatus::Running;
}

BtStatus patrol(BtContext& context) {
    Guard& guard = guardOf(context);
    const BtStatus status =
        moveTo(guard, guard.towardB ? guard.patrolB : guard.patrolA, context.deltaSeconds);
    if (status == BtStatus::Success) {
        guard.towardB = !guard.towardB;
    }
    return status;
}

void benchmarkGuards(u32 count) {
    Random random(686);
    BehaviorTreeBuilder b;
    const u32 root = b.reactiveSelector({b.reactiveSequence({b.condition(seesPlayer), b.action(chase)}),
                                         b.sequence({b.action(patrol), b.wait(0.5F)})});
    const auto def = std::make_shared<BehaviorTreeDef>(b.build(root));

    const auto makeScene = [&](bool parallel) {
        auto scene = std::make_unique<Scene>("guards");
        scene->systems()
            .add(ecs::Phase::Update, "guards", parallel ? parallelBehaviorTreeSystem : behaviorTreeSystem)
            .writes<BehaviorTree>()
            .writes<Guard>()
            .readsResource<Time>();
        for (u32 i = 0; i < count; ++i) {
            const Vec2 home{random.range(-100.0F, 100.0F), random.range(-100.0F, 100.0F)};
            const ecs::Entity guard = scene->spawn();
            scene->add<Guard>(guard, Guard{.position = home,
                                           .patrolA = home,
                                           .patrolB = home + Vec2{random.range(-8.0F, 8.0F), 4.0F},
                                           .towardB = true});
            BehaviorTree tree{def};
            // About one guard in five sees its player.
            tree.blackboard().set(Player, home + Vec2{i % 5 == 0 ? 3.0F : 40.0F, 0.0F});
            scene->add<BehaviorTree>(guard, std::move(tree));
        }
        return scene;
    };
    const auto frame = [](Scene& scene) {
        scene.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
        scene.run(ecs::Phase::Update);
    };

    const std::unique_ptr<Scene> single = makeScene(false);
    BENCHMARK(std::format("{} guards, one thread", count)) {
        frame(*single);
        return single->world().entityCount();
    };
    JobSystem jobs;
    const std::unique_ptr<Scene> parallel = makeScene(true);
    parallel->systems().setJobSystem(&jobs);
    BENCHMARK(std::format("{} guards, job system ({} workers)", count, jobs.workerCount())) {
        frame(*parallel);
        return parallel->world().entityCount();
    };
    parallel->systems().setJobSystem(nullptr);
}

} // namespace

TEST_CASE("Behavior trees: guards that patrol and chase", "[scene][behavior_tree][!benchmark]") {
    benchmarkGuards(500);
    benchmarkGuards(5000);
}
