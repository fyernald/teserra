// Camera transitions (#618): a camera eases to a position and a zoom, the follow rests meanwhile, and the end
// is told once.

#include <teserra/scene/camera_transition.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// One PostUpdate of `dt` seconds; returns how many CameraTransitionFinished events it sent.
int step(Scene& scene, f32 dt) {
    auto& events = scene.world().resource<ecs::Events<CameraTransitionFinished>>();
    ecs::EventCursor cursor = events.latest();
    scene.time().advance(dt, 0.02F);
    scene.run(ecs::Phase::PostUpdate);
    int count = 0;
    events.read(cursor, [&](const CameraTransitionFinished&) { ++count; });
    return count;
}

ecs::Entity addCamera(Scene& scene, Vec2 position, f32 zoom = 1.0F) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{.position = {position, 0.0F}});
    scene.add<CameraZoom>(camera, CameraZoom{.zoom = zoom, .min = 0.5F, .max = 4.0F, .current = zoom});
    return camera;
}

Vec2 positionOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Transform>(entity).position2D();
}

f32 zoomOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<CameraZoom>(entity).current;
}

} // namespace

TEST_CASE("transitionProgress: runs along the curve and is exactly 1 at the end", "[scene][camera]") {
    CameraTransition transition{.duration = 2.0F, .ease = Ease::Linear};
    CHECK(transitionProgress(transition) == Approx(0.0F));
    transition.time = 0.5F;
    CHECK(transitionProgress(transition) == Approx(0.25F));
    transition.time = 2.0F;
    CHECK(transitionProgress(transition) == 1.0F);
    transition.time = 7.0F;
    CHECK(transitionProgress(transition) == 1.0F);

    // No duration gets there at once.
    CHECK(transitionProgress(CameraTransition{.duration = 0.0F}) == 1.0F);
    // A curve that overshoots still ends exactly on 1.
    CameraTransition back{.duration = 1.0F, .ease = Ease::BackOut};
    back.time = 1.0F;
    CHECK(transitionProgress(back) == 1.0F);
}

TEST_CASE("blendZoom: steady on a logarithmic scale and exact at the ends", "[scene][camera]") {
    CHECK(blendZoom(1.0F, 4.0F, 0.0F) == 1.0F);
    CHECK(blendZoom(1.0F, 4.0F, 1.0F) == 4.0F);
    CHECK(blendZoom(1.0F, 4.0F, 0.5F) == Approx(2.0F));
    CHECK(blendZoom(4.0F, 1.0F, 0.5F) == Approx(2.0F));
    CHECK(blendZoom(0.0F, 3.0F, 0.5F) == 3.0F); // nothing to blend from
}

TEST_CASE("cameraTransitionSystem: a camera eases to a position and a zoom and tells when it is there",
          "[scene][camera]") {
    Scene scene("transition");
    const ecs::Entity camera = addCamera(scene, {2.0F, 2.0F});
    scene.add<CameraTransition>(
        camera,
        CameraTransition{.position = {12.0F, -8.0F}, .zoom = 4.0F, .duration = 1.0F, .ease = Ease::Linear});

    CHECK(step(scene, 0.1F) == 0); // the first frame starts at where the camera is
    CHECK(positionOf(scene, camera).x == Approx(2.0F));
    CHECK(zoomOf(scene, camera) == Approx(1.0F));

    int finished = 0;
    for (int frame = 0; frame < 5; ++frame) {
        finished += step(scene, 0.1F);
    }
    // Half a second in.
    CHECK(positionOf(scene, camera).x == Approx(7.0F));
    CHECK(positionOf(scene, camera).y == Approx(-3.0F));
    CHECK(zoomOf(scene, camera) == Approx(2.0F));
    CHECK(finished == 0);

    for (int frame = 0; frame < 20; ++frame) {
        finished += step(scene, 0.1F);
    }
    CHECK(positionOf(scene, camera).x == 12.0F);
    CHECK(positionOf(scene, camera).y == -8.0F);
    CHECK(zoomOf(scene, camera) == 4.0F);
    CHECK(finished == 1); // once
    CHECK(scene.world().get<CameraTransition>(camera).finished);
}

TEST_CASE("cameraTransitionSystem: the zoom stays between the limits of the CameraZoom", "[scene][camera]") {
    Scene scene("transition");
    const ecs::Entity camera = addCamera(scene, {0.0F, 0.0F});
    scene.add<CameraTransition>(camera, CameraTransition{.zoom = 100.0F, .duration = 0.5F});
    for (int frame = 0; frame < 20; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(zoomOf(scene, camera) == Approx(4.0F));
}

TEST_CASE("cameraTransitionSystem: a camera without a position move or a zoom leaves them alone",
          "[scene][camera]") {
    Scene scene("transition");
    const ecs::Entity camera = addCamera(scene, {5.0F, 6.0F}, 2.0F);
    scene.add<CameraTransition>(
        camera,
        CameraTransition{.position = {50.0F, 60.0F}, .movesPosition = false, .zoom = 0.0F, .duration = 0.3F});
    for (int frame = 0; frame < 10; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, camera).x == 5.0F);
    CHECK(zoomOf(scene, camera) == 2.0F);
    CHECK(scene.world().get<CameraTransition>(camera).finished);
}

TEST_CASE("cameraTransitionSystem: the follow rests during a transition and takes over after it",
          "[scene][camera]") {
    Scene scene("transition");
    const ecs::Entity target = scene.spawn();
    scene.add<Transform>(target, Transform{.position = {100.0F, 0.0F, 0.0F}});
    const ecs::Entity camera = addCamera(scene, {0.0F, 0.0F});
    scene.add<CameraFollow>(camera, CameraFollow{.target = target, .smoothTime = 0.2F});
    step(scene, 0.016F); // the follow's first frame puts the camera on its target
    scene.world().get<Transform>(camera).position = Vec3{0.0F};

    scene.add<CameraTransition>(
        camera, CameraTransition{.position = {10.0F, 0.0F}, .duration = 1.0F, .ease = Ease::Linear});
    for (int frame = 0; frame < 5; ++frame) {
        step(scene, 0.1F);
    }
    // Moving along the transition's path, not toward the target 100 away.
    CHECK(positionOf(scene, camera).x == Approx(4.0F));

    for (int frame = 0; frame < 30; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, camera).x > 90.0F); // the follow has taken over
}

TEST_CASE("cameraTransitionSystem: game time stops it, unscaled time does not", "[scene][camera]") {
    Scene scene("transition");
    const ecs::Entity game = addCamera(scene, {0.0F, 0.0F});
    const ecs::Entity real = addCamera(scene, {0.0F, 0.0F});
    scene.add<CameraTransition>(
        game, CameraTransition{.position = {10.0F, 0.0F}, .duration = 1.0F, .ease = Ease::Linear});
    scene.add<CameraTransition>(
        real, CameraTransition{
                  .position = {10.0F, 0.0F}, .duration = 1.0F, .ease = Ease::Linear, .unscaled = true});
    step(scene, 0.1F);

    scene.time().setTimeScale(0.0F);
    for (int frame = 0; frame < 5; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, game).x == Approx(0.0F));
    CHECK(positionOf(scene, real).x == Approx(5.0F));
}
