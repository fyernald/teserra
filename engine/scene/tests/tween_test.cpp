// Tweens (#428): once, loop and ping-pong at their boundaries, including steps longer than the duration,
// delays, several tracks, TweenFinished once, replacing a track, and no allocation in steady state.

#include <teserra/scene/tween.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

struct Fixture {
    ecs::Entity add(const Tween& tween) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        level.add<Tween>(entity, tween);
        return entity;
    }

    // One frame of `dt`: events turn over, then Update runs.
    void step(f32 dt) {
        level.run(ecs::Phase::PreUpdate);
        level.time().advance(dt, dt);
        level.run(ecs::Phase::Update);
        level.world().resource<ecs::Events<TweenFinished>>().read(
            cursor, [this](const TweenFinished& event) { finished.push_back(event); });
    }

    Transform& transform(ecs::Entity entity) { return level.world().get<Transform>(entity); }
    Tween& tween(ecs::Entity entity) { return level.world().get<Tween>(entity); }

    Scene level{"tween"};
    ecs::EventCursor cursor;
    std::vector<TweenFinished> finished;
};

Tween one(const TweenTrack& track) {
    Tween tween;
    REQUIRE(tween.add(track));
    return tween;
}

// A second from the origin to (10, 20).
TweenTrack slide() {
    return TweenTrack::position({0.0F, 0.0F, 0.0F}, {10.0F, 20.0F, 0.0F}, 1.0F);
}

} // namespace

TEST_CASE("Tween: once ends exactly on `to`, sends TweenFinished once and frees its slot", "[scene][tween]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.add(one(slide()));
    fixture.step(0.25F);
    CHECK(fixture.transform(entity).position.x == Approx(2.5F));
    CHECK(fixture.transform(entity).position.y == Approx(5.0F));
    CHECK(fixture.finished.empty());
    fixture.step(5.0F); // far past the end in one step
    CHECK(fixture.transform(entity).position == Vec3{10.0F, 20.0F, 0.0F});
    CHECK(fixture.tween(entity).count == 0);
    REQUIRE(fixture.finished.size() == 1);
    CHECK(fixture.finished[0].entity == entity);
    CHECK(fixture.finished[0].target == TweenTarget::Position);
    fixture.transform(entity).position = {1.0F, 1.0F, 1.0F};
    fixture.step(0.25F);
    CHECK(fixture.finished.size() == 1);
    CHECK(fixture.transform(entity).position == Vec3{1.0F, 1.0F, 1.0F}); // left alone
}

TEST_CASE("Tween: loop starts over and ping-pong turns back, across many periods in one step",
          "[scene][tween]") {
    Fixture fixture;
    const ecs::Entity loop = fixture.add(one(slide().repeating(TweenMode::Loop)));
    const ecs::Entity pong = fixture.add(one(slide().repeating(TweenMode::PingPong)));
    fixture.step(0.75F);
    CHECK(fixture.transform(loop).position.x == Approx(7.5F));
    CHECK(fixture.transform(pong).position.x == Approx(7.5F));
    fixture.step(0.5F); // 1.25 s
    CHECK(fixture.transform(loop).position.x == Approx(2.5F));
    CHECK(fixture.transform(pong).position.x == Approx(7.5F));
    fixture.step(6.5F); // 7.75 s: three periods and more at once
    CHECK(fixture.transform(loop).position.x == Approx(7.5F));
    CHECK(fixture.transform(pong).position.x == Approx(2.5F));
    CHECK(fixture.tween(loop).count == 1);
    CHECK(fixture.finished.empty());
    // The kept time stays within a period.
    CHECK(fixture.tween(loop).tracks[0].time <= 1.0F);
    CHECK(fixture.tween(pong).tracks[0].time <= 2.0F);
}

TEST_CASE("Tween: a delayed track holds `from`, then runs", "[scene][tween]") {
    Fixture fixture;
    const ecs::Entity entity =
        fixture.add(one(TweenTrack::position({4.0F, 0.0F, 0.0F}, {8.0F, 0.0F, 0.0F}, 1.0F).delayed(0.5F)));
    fixture.step(0.25F);
    CHECK(fixture.transform(entity).position.x == Approx(4.0F));
    fixture.step(0.75F); // 1.0 s: half way
    CHECK(fixture.transform(entity).position.x == Approx(6.0F));
    fixture.step(0.5F);
    CHECK(fixture.transform(entity).position.x == Approx(8.0F));
    CHECK(fixture.finished.size() == 1);
}

TEST_CASE("Tween: one track per target, up to four; a new one replaces the old", "[scene][tween]") {
    Tween tween;
    CHECK(tween.add(TweenTrack::position(Vec3{0.0F}, Vec3{1.0F}, 1.0F)));
    CHECK(tween.add(TweenTrack::scale(Vec3{1.0F}, Vec3{2.0F}, 1.0F)));
    CHECK(tween.add(TweenTrack::rotation(0.0F, 1.0F, 1.0F)));
    CHECK(tween.add(TweenTrack::spriteColor(Color{}, Color{}, 1.0F)));
    CHECK_FALSE(tween.add(TweenTrack::textColor(Color{}, Color{}, 1.0F))); // full
    CHECK(tween.add(TweenTrack::scale(Vec3{1.0F}, Vec3{3.0F}, 2.0F)));     // replaces
    CHECK(tween.count == 4);
    CHECK(tween.has(TweenTarget::Scale));
    CHECK_FALSE(tween.has(TweenTarget::TextColor));
    CHECK(tween.stop(TweenTarget::Scale));
    CHECK_FALSE(tween.stop(TweenTarget::Scale));
    CHECK(tween.count == 3);
}

TEST_CASE("Tween: several tracks run together, and a zero duration ends on its first step",
          "[scene][tween]") {
    Fixture fixture;
    Tween tween;
    REQUIRE(tween.add(TweenTrack::scale(Vec3{1.0F}, Vec3{3.0F}, 1.0F)));
    REQUIRE(tween.add(TweenTrack::rotation(0.0F, 1.0F, 0.0F)));
    const ecs::Entity entity = fixture.add(tween);
    fixture.step(0.5F);
    CHECK(fixture.transform(entity).scale.x == Approx(2.0F));
    CHECK(fixture.transform(entity).rotation2D() == Approx(1.0F));
    REQUIRE(fixture.finished.size() == 1);
    CHECK(fixture.finished[0].target == TweenTarget::Rotation);
    CHECK(fixture.tween(entity).count == 1);
}

TEST_CASE("Tween: no allocation in steady state", "[scene][tween]") {
    Fixture fixture;
    for (int i = 0; i < 100; ++i) {
        static_cast<void>(
            fixture.add(one(TweenTrack::scale(Vec3{1.0F}, Vec3{2.0F}, 0.3F).repeating(TweenMode::PingPong))));
    }
    fixture.step(0.1F);
    fixture.step(0.1F);
    const test::AllocationCounter allocations;
    fixture.level.time().advance(0.1F, 0.1F);
    fixture.level.run(ecs::Phase::Update);
    CHECK(allocations.count() == 0);
}

TEST_CASE("Tween: an unscaled track runs while game time is stopped", "[scene][tween]") {
    Fixture fixture;
    const ecs::Entity game = fixture.add(one(slide()));
    const ecs::Entity menu = fixture.add(one(slide().onRealTime()));
    fixture.level.time().setTimeScale(0.0F);
    fixture.level.time().advance(0.5F, 0.02F);
    fixture.level.run(ecs::Phase::Update);
    CHECK(fixture.transform(game).position.x == 0.0F);
    CHECK(fixture.transform(menu).position.x == Approx(5.0F));
}
