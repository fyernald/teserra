// Camera follow (#617): the spring is frame-rate independent, the dead zone and the limits are pure
// functions, and the system moves a camera toward its target on game time.

#include <teserra/scene/camera_follow.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/step_motion.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// Runs `frames` frames of `dt` seconds of game time, each one PostUpdate.
void runFrames(Scene& scene, int frames, f32 dt) {
    for (int frame = 0; frame < frames; ++frame) {
        scene.time().advance(dt, 0.02F);
        scene.run(ecs::Phase::PostUpdate);
    }
}

ecs::Entity addFollower(Scene& scene, ecs::Entity target, CameraFollow follow = {}) {
    follow.target = target;
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{});
    scene.add<CameraFollow>(camera, follow);
    return camera;
}

ecs::Entity addTarget(Scene& scene, Vec2 position) {
    const ecs::Entity target = scene.spawn();
    scene.add<Transform>(target, Transform{.position = {position, 0.0F}});
    return target;
}

} // namespace

TEST_CASE("smoothDamp: reaches the target without overshooting", "[scene][camera]") {
    Vec2 position{0.0F};
    Vec2 velocity{0.0F};
    f32 farthest = 0.0F;
    for (int step = 0; step < 600; ++step) {
        position = smoothDamp(position, {10.0F, -4.0F}, velocity, 0.3F, 1.0F / 60.0F);
        farthest = std::max(farthest, position.x);
    }

    CHECK(position.x == Approx(10.0F).margin(1e-3F));
    CHECK(position.y == Approx(-4.0F).margin(1e-3F));
    CHECK(farthest <= 10.0F + 1e-4F);
}

TEST_CASE("smoothDamp: the same path however the time is cut into steps", "[scene][camera]") {
    const auto after = [](int steps) {
        Vec2 position{0.0F};
        Vec2 velocity{0.0F};
        for (int step = 0; step < steps; ++step) {
            position = smoothDamp(position, {8.0F, 2.0F}, velocity, 0.25F, 1.0F / static_cast<f32>(steps));
        }
        return position;
    };

    // One second of game time at 30, 60 and 144 steps.
    CHECK(after(30).x == Approx(after(144).x).margin(1e-4F));
    CHECK(after(60).x == Approx(after(144).x).margin(1e-4F));
    CHECK(after(60).y == Approx(after(144).y).margin(1e-4F));
}

TEST_CASE("smoothDamp: a smooth time of 0 jumps and a dt of 0 holds", "[scene][camera]") {
    Vec2 velocity{3.0F, 3.0F};
    CHECK(smoothDamp({1.0F, 1.0F}, {5.0F, 6.0F}, velocity, 0.0F, 0.016F) == Vec2{5.0F, 6.0F});
    CHECK(velocity == Vec2{0.0F});

    velocity = Vec2{3.0F, 3.0F};
    CHECK(smoothDamp({1.0F, 1.0F}, {5.0F, 6.0F}, velocity, 0.5F, 0.0F) == Vec2{1.0F, 1.0F});
    CHECK(velocity == Vec2{3.0F, 3.0F});
}

TEST_CASE("applyDeadZone: the camera moves only when the target leaves the box", "[scene][camera]") {
    const Vec2 half{2.0F, 1.0F};

    CHECK(applyDeadZone({0.0F, 0.0F}, {1.5F, -0.5F}, half) == Vec2{0.0F, 0.0F});
    CHECK(applyDeadZone({0.0F, 0.0F}, {2.0F, 1.0F}, half) == Vec2{0.0F, 0.0F}); // on the edge
    // 5 right of the middle: the box's right edge ends up on the target, 3 to the right.
    const Vec2 right = applyDeadZone({0.0F, 0.0F}, {5.0F, 0.0F}, half);
    CHECK(right.x == Approx(3.0F));
    CHECK(right.y == 0.0F);
    // Each axis alone, and to the other side.
    CHECK(applyDeadZone({10.0F, 10.0F}, {7.0F, 20.0F}, half) == Vec2{9.0F, 19.0F});
    CHECK(applyDeadZone({0.0F, 0.0F}, {-4.0F, 0.0F}, {0.0F, 0.0F}) == Vec2{-4.0F, 0.0F});
}

TEST_CASE("limitView: the view stays inside the rectangle", "[scene][camera]") {
    const Vec2 min{-20.0F, -10.0F};
    const Vec2 max{20.0F, 10.0F};
    const Vec2 half{8.0F, 4.5F};

    CHECK(limitView({0.0F, 0.0F}, half, min, max) == Vec2{0.0F, 0.0F});
    CHECK(limitView({19.0F, 9.0F}, half, min, max) == Vec2{12.0F, 5.5F});
    CHECK(limitView({-50.0F, -50.0F}, half, min, max) == Vec2{-12.0F, -5.5F});
}

TEST_CASE("limitView: a view larger than the rectangle is centered on it", "[scene][camera]") {
    // Wider than the rectangle (half 30 against 20): centered; taller view fits: clamped.
    CHECK(limitView({100.0F, 100.0F}, {30.0F, 4.0F}, {-20.0F, -10.0F}, {20.0F, 10.0F}) == Vec2{0.0F, 6.0F});
}

TEST_CASE("Camera follow: the first frame jumps to the target, then the camera closes in",
          "[scene][camera]") {
    Scene level{"follow"};
    const ecs::Entity target = addTarget(level, {10.0F, 5.0F});
    const ecs::Entity camera = addFollower(level, target, {.offset = {0.0F, 1.0F}, .smoothTime = 0.2F});
    level.world().get<Transform>(camera).position.z = 7.0F;

    runFrames(level, 1, 1.0F / 60.0F);
    CHECK(level.world().get<Transform>(camera).position2D() == Vec2{10.0F, 6.0F});
    CHECK(level.world().get<Transform>(camera).position.z == 7.0F); // z is the game's

    level.world().get<Transform>(target).setPosition2D({20.0F, 5.0F});
    runFrames(level, 1, 1.0F / 60.0F);
    const f32 early = level.world().get<Transform>(camera).position.x;
    CHECK(early > 10.0F);
    CHECK(early < 20.0F);
    runFrames(level, 120, 1.0F / 60.0F);
    CHECK(level.world().get<Transform>(camera).position.x == Approx(20.0F).margin(1e-2F));
    CHECK(level.world().get<Transform>(camera).position.y == Approx(6.0F).margin(1e-2F));
}

TEST_CASE("Camera follow: the dead zone keeps the camera still while the target stays inside",
          "[scene][camera]") {
    Scene level{"dead zone"};
    const ecs::Entity target = addTarget(level, {0.0F, 0.0F});
    const ecs::Entity camera = addFollower(level, target, {.smoothTime = 0.0F, .deadZone = {2.0F, 2.0F}});
    runFrames(level, 1, 0.016F);

    level.world().get<Transform>(target).setPosition2D({1.5F, -1.0F});
    runFrames(level, 1, 0.016F);
    CHECK(level.world().get<Transform>(camera).position2D() == Vec2{0.0F, 0.0F});

    level.world().get<Transform>(target).setPosition2D({6.0F, 0.0F});
    runFrames(level, 1, 0.016F);
    CHECK(level.world().get<Transform>(camera).position.x == Approx(4.0F));
}

TEST_CASE("Camera follow: look-ahead goes in the direction of the target's move and fades when it stops",
          "[scene][camera]") {
    Scene level{"look ahead"};
    const ecs::Entity target = addTarget(level, {0.0F, 0.0F});
    const ecs::Entity camera =
        addFollower(level, target, {.smoothTime = 0.0F, .lookAhead = 3.0F, .lookAheadSmoothTime = 0.1F});
    runFrames(level, 1, 0.016F);

    for (int frame = 0; frame < 120; ++frame) {
        level.world().get<Transform>(target).position.x += 0.1F;
        runFrames(level, 1, 1.0F / 60.0F);
    }
    const f32 ahead =
        level.world().get<Transform>(camera).position.x - level.world().get<Transform>(target).position.x;
    CHECK(ahead == Approx(3.0F).margin(0.05F));

    runFrames(level, 120, 1.0F / 60.0F); // the target stands still
    CHECK(level.world().get<Transform>(camera).position.x ==
          Approx(level.world().get<Transform>(target).position.x).margin(0.02F));
}

TEST_CASE("Camera follow: game time freezes the camera, a missing target leaves it", "[scene][camera]") {
    Scene level{"hold"};
    const ecs::Entity target = addTarget(level, {0.0F, 0.0F});
    const ecs::Entity camera = addFollower(level, target, {.smoothTime = 0.0F});
    runFrames(level, 1, 0.016F);

    level.time().setTimeScale(0.0F);
    level.world().get<Transform>(target).setPosition2D({9.0F, 9.0F});
    runFrames(level, 3, 0.016F);
    CHECK(level.world().get<Transform>(camera).position2D() == Vec2{0.0F, 0.0F});

    level.time().setTimeScale(1.0F);
    level.world().destroy(target);
    runFrames(level, 3, 0.016F);
    CHECK(level.world().get<Transform>(camera).position2D() == Vec2{0.0F, 0.0F});
}

TEST_CASE("Camera follow: a child target is followed by its world position", "[scene][camera]") {
    Scene level{"child"};
    const ecs::Entity parent = addTarget(level, {10.0F, 0.0F});
    const ecs::Entity child = level.spawn();
    level.add<Transform>(child, Transform{.position = {2.0F, 3.0F, 0.0F}});
    setParent(level.world(), child, parent);
    const ecs::Entity camera = addFollower(level, child, {.smoothTime = 0.0F});

    runFrames(level, 3, 0.016F); // the world transform exists from the first pass

    CHECK(level.world().get<Transform>(camera).position2D() == Vec2{12.0F, 3.0F});
}

TEST_CASE("CameraFollow: follows a body where it is drawn", "[scene][camera][physics]") {
    Scene scene("follow");
    const ecs::Entity target = addTarget(scene, {2.0F, 0.0F});
    scene.add<StepMotion2D>(target, StepMotion2D{.fromPosition = {1.0F, 0.0F}, .toPosition = {2.0F, 0.0F}});
    const ecs::Entity camera = addFollower(scene, target);
    scene.time().setFixedStepFraction(0.25F);
    runFrames(scene, 1, 0.02F);
    CHECK(scene.world().get<Transform>(camera).position2D() == Vec2{1.25F, 0.0F});
}
