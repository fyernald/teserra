// Tweens (#428): 10,000 entities, each with a ping-pong scale tween; then each with position, scale and
// rotation tracks. The cost of a frame's tween system alone. Run the Release build:
// `teserra_scene_bench "[tween]"`.

#include <teserra/core/types.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/tween.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using namespace teserra::scene;

namespace {

void fill(Scene& level, bool threeTracks) {
    for (int i = 0; i < 10'000; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        Tween tween;
        const f32 duration = 0.2F + (0.01F * static_cast<f32>(i % 17));
        static_cast<void>(tween.add(TweenTrack::scale(Vec3{1.0F}, Vec3{1.2F}, duration, Ease::SineInOut)
                                        .repeating(TweenMode::PingPong)));
        if (threeTracks) {
            static_cast<void>(tween.add(TweenTrack::position(Vec3{0.0F}, Vec3{1.0F}, duration, Ease::CubicOut)
                                            .repeating(TweenMode::Loop)));
            static_cast<void>(tween.add(
                TweenTrack::rotation(0.0F, 1.0F, duration, Ease::BackOut).repeating(TweenMode::Loop)));
        }
        level.add<Tween>(entity, tween);
    }
}

// The tween system alone, in a schedule of its own.
void addTweenSystem(ecs::Schedule& schedule) {
    schedule.add(ecs::Phase::Update, "tween", tweenSystem)
        .writes<Tween>()
        .writes<Transform>()
        .readsResource<Time>()
        .sendsEvents<TweenFinished>();
}

} // namespace

TEST_CASE("Tween: 10,000 tweened entities", "[scene][tween][!benchmark]") {
    Scene one("one-track");
    fill(one, false);
    Scene three("three-tracks");
    fill(three, true);
    ecs::Schedule schedule;
    addTweenSystem(schedule);
    one.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    three.time().advance(1.0F / 60.0F, 1.0F / 60.0F);

    BENCHMARK("one track each") {
        schedule.run(ecs::Phase::Update, one.world());
        return one.world().resource<Time>().frame();
    };
    BENCHMARK("three tracks each") {
        schedule.run(ecs::Phase::Update, three.world());
        return three.world().resource<Time>().frame();
    };
}
