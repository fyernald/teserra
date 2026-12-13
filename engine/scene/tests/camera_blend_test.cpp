// Camera blends (#618): the output camera moves from one shot to another, reading both every frame, and keeps
// riding the shot it arrived at.

#include <teserra/scene/camera_blend.hpp>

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

// One PostUpdate of `dt` seconds; returns how many CameraBlendFinished events it sent.
int step(Scene& scene, f32 dt) {
    auto& events = scene.world().resource<ecs::Events<CameraBlendFinished>>();
    ecs::EventCursor cursor = events.latest();
    scene.time().advance(dt, 0.02F);
    scene.run(ecs::Phase::PostUpdate);
    int count = 0;
    events.read(cursor, [&](const CameraBlendFinished&) { ++count; });
    return count;
}

// A camera or a shot: a Transform and a CameraZoom, which is all a blend reads.
ecs::Entity addPose(Scene& scene, Vec2 position, f32 zoom = 1.0F) {
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = {position, 0.0F}});
    scene.add<CameraZoom>(entity, CameraZoom{.zoom = zoom, .min = 0.5F, .max = 4.0F, .current = zoom});
    return entity;
}

Vec2 positionOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Transform>(entity).position2D();
}

f32 zoomOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<CameraZoom>(entity).current;
}

void moveTo(Scene& scene, ecs::Entity entity, Vec2 position) {
    scene.world().get<Transform>(entity).setPosition2D(position);
}

} // namespace

TEST_CASE("blendProgress: runs along the curve and is exactly 1 at the end", "[scene][camera]") {
    CameraBlend blend{.duration = 2.0F, .ease = Ease::Linear};
    CHECK(blendProgress(blend) == Approx(0.0F));
    blend.time = 0.5F;
    CHECK(blendProgress(blend) == Approx(0.25F));
    blend.time = 2.0F;
    CHECK(blendProgress(blend) == 1.0F);
    blend.time = 9.0F;
    CHECK(blendProgress(blend) == 1.0F);

    CHECK(blendProgress(CameraBlend{.duration = 0.0F}) == 1.0F);
    CameraBlend back{.duration = 1.0F, .ease = Ease::BackOut};
    back.time = 1.0F;
    CHECK(blendProgress(back) == 1.0F);
}

TEST_CASE("cameraBlendSystem: the output eases from where it is to a shot, then tells once",
          "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {2.0F, 2.0F});
    const ecs::Entity shot = addPose(scene, {12.0F, -8.0F}, 4.0F);
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear});

    CHECK(step(scene, 0.1F) == 0); // the first frame starts at where the output is
    CHECK(positionOf(scene, output).x == Approx(2.0F));
    CHECK(zoomOf(scene, output) == Approx(1.0F));

    int finished = 0;
    for (int frame = 0; frame < 5; ++frame) {
        finished += step(scene, 0.1F);
    }
    // Half a second in: the middle of the way, and the middle of the zoom on a logarithmic scale.
    CHECK(positionOf(scene, output).x == Approx(7.0F));
    CHECK(positionOf(scene, output).y == Approx(-3.0F));
    CHECK(zoomOf(scene, output) == Approx(2.0F));
    CHECK(finished == 0);

    for (int frame = 0; frame < 20; ++frame) {
        finished += step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == 12.0F);
    CHECK(positionOf(scene, output).y == -8.0F);
    CHECK(zoomOf(scene, output) == 4.0F);
    CHECK(finished == 1);
    CHECK(scene.world().get<CameraBlend>(output).finished);
}

TEST_CASE("cameraBlendSystem: the event names the camera and the shot", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity shot = addPose(scene, {1.0F, 0.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 0.0F});

    auto& events = scene.world().resource<ecs::Events<CameraBlendFinished>>();
    ecs::EventCursor cursor = events.latest();
    scene.time().advance(0.1F, 0.02F);
    scene.run(ecs::Phase::PostUpdate);
    int seen = 0;
    events.read(cursor, [&](const CameraBlendFinished& event) {
        CHECK(event.camera == output);
        CHECK(event.to == shot);
        ++seen;
    });
    CHECK(seen == 1);
}

TEST_CASE("cameraBlendSystem: a shot that moves is followed, during the blend and after it",
          "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity shot = addPose(scene, {10.0F, 0.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear});

    step(scene, 0.1F);
    moveTo(scene, shot, {20.0F, 0.0F}); // the shot runs away while the blend is on its way
    for (int frame = 0; frame < 5; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == Approx(10.0F)); // half of the way to where the shot is now

    for (int frame = 0; frame < 10; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == Approx(20.0F));

    // It stays on the shot after arriving.
    moveTo(scene, shot, {-5.0F, 3.0F});
    step(scene, 0.1F);
    CHECK(positionOf(scene, output).x == Approx(-5.0F));
    CHECK(positionOf(scene, output).y == Approx(3.0F));
}

TEST_CASE("cameraBlendSystem: a blend that starts from a shot follows that shot too", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {100.0F, 100.0F}, 2.0F); // wherever it was left
    const ecs::Entity from = addPose(scene, {0.0F, 0.0F}, 1.0F);
    const ecs::Entity to = addPose(scene, {10.0F, 0.0F}, 1.0F);
    scene.add<CameraBlend>(output,
                           CameraBlend{.from = from, .to = to, .duration = 1.0F, .ease = Ease::Linear});

    step(scene, 0.1F);
    CHECK(positionOf(scene, output).x ==
          Approx(0.0F)); // the blend starts on `from`, not where the output was
    CHECK(positionOf(scene, output).y == Approx(0.0F));
    CHECK(zoomOf(scene, output) == Approx(1.0F));

    moveTo(scene, from, {-10.0F, 0.0F});
    for (int frame = 0; frame < 5; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == Approx(0.0F)); // the middle of -10 and 10
}

TEST_CASE("cameraBlendSystem: switching to another shot mid-blend does not jump", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity first = addPose(scene, {10.0F, 0.0F}, 2.0F);
    const ecs::Entity second = addPose(scene, {0.0F, 40.0F}, 1.0F);
    scene.add<CameraBlend>(output, CameraBlend{.to = first, .duration = 1.0F, .ease = Ease::Linear});
    for (int frame = 0; frame < 6; ++frame) {
        step(scene, 0.1F);
    }
    const Vec2 before = positionOf(scene, output);
    const f32 zoomBefore = zoomOf(scene, output);
    CHECK(before.x == Approx(5.0F));

    scene.world().get<CameraBlend>(output) =
        CameraBlend{.to = second, .duration = 1.0F, .ease = Ease::Linear};
    step(scene, 0.1F);
    CHECK(positionOf(scene, output).x == Approx(before.x));
    CHECK(positionOf(scene, output).y == Approx(before.y));
    CHECK(zoomOf(scene, output) == Approx(zoomBefore));

    for (int frame = 0; frame < 20; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == Approx(0.0F));
    CHECK(positionOf(scene, output).y == Approx(40.0F));
    CHECK(zoomOf(scene, output) == Approx(1.0F));
}

TEST_CASE("cameraBlendSystem: no duration cuts to the shot", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity shot = addPose(scene, {7.0F, 8.0F}, 2.0F);
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 0.0F});
    CHECK(step(scene, 0.1F) == 1);
    CHECK(positionOf(scene, output).x == 7.0F);
    CHECK(positionOf(scene, output).y == 8.0F);
    CHECK(zoomOf(scene, output) == 2.0F);
}

TEST_CASE("cameraBlendSystem: a missing shot ends the blend at once and the output stays",
          "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {3.0F, 4.0F});
    scene.add<CameraBlend>(output, CameraBlend{.duration = 1.0F}); // no shot at all
    CHECK(step(scene, 0.1F) == 1);
    CHECK(step(scene, 0.1F) == 0); // once
    CHECK(positionOf(scene, output).x == 3.0F);

    // A shot that is destroyed during the blend: the output stays where it is.
    const ecs::Entity shot = addPose(scene, {50.0F, 0.0F});
    const ecs::Entity other = addPose(scene, {0.0F, 0.0F});
    scene.add<CameraBlend>(other, CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear});
    step(scene, 0.1F);
    for (int frame = 0; frame < 3; ++frame) {
        step(scene, 0.1F);
    }
    const f32 x = positionOf(scene, other).x;
    CHECK(x == Approx(15.0F));
    scene.world().destroy(shot);
    CHECK(step(scene, 0.1F) == 1);
    CHECK(positionOf(scene, other).x == Approx(x));
}

TEST_CASE("cameraBlendSystem: a shot that is the output itself is no shot", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {3.0F, 4.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = output, .duration = 1.0F});
    CHECK(step(scene, 0.1F) == 1);
    CHECK(positionOf(scene, output).x == 3.0F);
}

TEST_CASE("cameraBlendSystem: the zoom stays between the limits of the output", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity shot = scene.spawn();
    scene.add<Transform>(shot, Transform{});
    scene.add<CameraZoom>(shot, CameraZoom{.zoom = 100.0F, .min = 0.1F, .max = 200.0F, .current = 100.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 0.5F});
    for (int frame = 0; frame < 20; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(zoomOf(scene, output) == Approx(4.0F));
}

TEST_CASE("cameraBlendSystem: a zoom is blended only when both ends have one", "[scene][camera]") {
    Scene scene("blend");
    // A shot without a CameraZoom leaves the output's zoom alone.
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F}, 2.0F);
    const ecs::Entity bare = scene.spawn();
    scene.add<Transform>(bare, Transform{.position = {10.0F, 0.0F, 0.0F}});
    scene.add<CameraBlend>(output, CameraBlend{.to = bare, .duration = 0.3F});
    for (int frame = 0; frame < 10; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x == 10.0F);
    CHECK(zoomOf(scene, output) == 2.0F);

    // An output without a CameraZoom is only moved.
    const ecs::Entity plain = scene.spawn();
    scene.add<Transform>(plain, Transform{});
    const ecs::Entity zoomed = addPose(scene, {4.0F, 0.0F}, 3.0F);
    scene.add<CameraBlend>(plain, CameraBlend{.to = zoomed, .duration = 0.3F});
    for (int frame = 0; frame < 10; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, plain).x == 4.0F);
    CHECK_FALSE(scene.world().has<CameraZoom>(plain));
}

TEST_CASE("cameraBlendSystem: the output's follow rests for as long as it has a blend", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity target = scene.spawn();
    scene.add<Transform>(target, Transform{.position = {100.0F, 0.0F, 0.0F}});
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    scene.add<CameraFollow>(output, CameraFollow{.target = target, .smoothTime = 0.2F});
    const ecs::Entity shot = addPose(scene, {10.0F, 0.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear});

    for (int frame = 0; frame < 40; ++frame) {
        step(scene, 0.1F);
    }
    // On the shot, not on the target 100 away, long after the blend arrived.
    CHECK(positionOf(scene, output).x == Approx(10.0F));

    // With the blend gone the follow takes over again.
    scene.world().remove<CameraBlend>(output);
    for (int frame = 0; frame < 40; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, output).x > 90.0F);
}

TEST_CASE("cameraBlendSystem: a shot's own follow moves it, and the blend rides along", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity player = scene.spawn();
    scene.add<Transform>(player, Transform{.position = {30.0F, 0.0F, 0.0F}});
    const ecs::Entity shot = addPose(scene, {0.0F, 0.0F});
    scene.add<CameraFollow>(shot, CameraFollow{.target = player, .smoothTime = 0.0F});
    const ecs::Entity output = addPose(scene, {0.0F, 0.0F});
    scene.add<CameraBlend>(output, CameraBlend{.to = shot, .duration = 0.5F, .ease = Ease::Linear});
    for (int frame = 0; frame < 20; ++frame) {
        step(scene, 0.1F);
    }
    // The shot follows the player and the output follows the shot, within the same frame.
    moveTo(scene, player, {44.0F, 0.0F});
    step(scene, 0.1F);
    CHECK(positionOf(scene, output).x == Approx(positionOf(scene, shot).x));
    CHECK(positionOf(scene, output).x == Approx(44.0F));
}

TEST_CASE("cameraBlendSystem: game time stops it, unscaled time does not", "[scene][camera]") {
    Scene scene("blend");
    const ecs::Entity shot = addPose(scene, {10.0F, 0.0F});
    const ecs::Entity game = addPose(scene, {0.0F, 0.0F});
    const ecs::Entity real = addPose(scene, {0.0F, 0.0F});
    scene.add<CameraBlend>(game, CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear});
    scene.add<CameraBlend>(real,
                           CameraBlend{.to = shot, .duration = 1.0F, .ease = Ease::Linear, .unscaled = true});
    step(scene, 0.1F);

    scene.time().setTimeScale(0.0F);
    for (int frame = 0; frame < 5; ++frame) {
        step(scene, 0.1F);
    }
    CHECK(positionOf(scene, game).x == Approx(0.0F));
    CHECK(positionOf(scene, real).x == Approx(5.0F));
}
