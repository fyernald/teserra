// Camera zoom (#618): the limits, the whole-pixel steps and the spring are pure functions, and the system
// moves a zoom toward its goal on game time.

#include <teserra/scene/camera_zoom.hpp>

#include <teserra/scene/scene.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

void runFrames(Scene& scene, int frames, f32 dt) {
    for (int frame = 0; frame < frames; ++frame) {
        scene.time().advance(dt, 0.02F);
        scene.run(ecs::Phase::PostUpdate);
    }
}

} // namespace

TEST_CASE("clampZoom: keeps a zoom inside its limits", "[scene][camera]") {
    CHECK(clampZoom(2.0F, 0.5F, 4.0F) == Approx(2.0F));
    CHECK(clampZoom(10.0F, 0.5F, 4.0F) == Approx(4.0F));
    CHECK(clampZoom(0.1F, 0.5F, 4.0F) == Approx(0.5F));
    // A zoom that is not above 0 has nothing to keep; a max below the min gives the min.
    CHECK(clampZoom(0.0F, 0.5F, 4.0F) == Approx(0.5F));
    CHECK(clampZoom(-3.0F, 0.5F, 4.0F) == Approx(0.5F));
    CHECK(clampZoom(std::numeric_limits<f32>::quiet_NaN(), 0.5F, 4.0F) == Approx(0.5F));
    CHECK(clampZoom(2.0F, 3.0F, 1.0F) == Approx(3.0F));
}

TEST_CASE("zoomedHeight: a plain zoom divides the height", "[scene][camera]") {
    CHECK(zoomedHeight(10.0F, 1.0F, false, 720.0F, 16.0F) == Approx(10.0F));
    CHECK(zoomedHeight(10.0F, 2.0F, false, 720.0F, 16.0F) == Approx(5.0F));
    CHECK(zoomedHeight(10.0F, 0.5F, false, 720.0F, 16.0F) == Approx(20.0F));
    // Without a size or a pixel scale, whole pixels have nothing to round.
    CHECK(zoomedHeight(10.0F, 2.0F, true, 720.0F, 0.0F) == Approx(5.0F));
    CHECK(zoomedHeight(10.0F, 2.0F, true, 0.0F, 16.0F) == Approx(5.0F));
}

TEST_CASE("zoomedHeight: whole pixels give a whole number of screen pixels per texel", "[scene][camera]") {
    constexpr f32 kViewport = 720.0F;
    constexpr f32 kPixelsPerUnit = 16.0F;
    // 720 / (16 * 10) = 4.5 screen pixels a texel at zoom 1.
    for (const f32 zoom : {0.3F, 0.5F, 0.9F, 1.0F, 1.3F, 1.7F, 2.2F, 3.0F}) {
        const f32 height = zoomedHeight(10.0F, zoom, true, kViewport, kPixelsPerUnit);
        const f32 scale = kViewport / (kPixelsPerUnit * height);
        INFO("zoom " << zoom << " scale " << scale);
        CHECK(scale == Approx(std::round(scale)).margin(1e-4F));
        CHECK(scale >= 1.0F);
    }
    // 4.5 * 2 = 9, and the steps do not skip: a little more than 4.5 still shows 5.
    CHECK(kViewport / (kPixelsPerUnit * zoomedHeight(10.0F, 2.0F, true, kViewport, kPixelsPerUnit)) ==
          Approx(9.0F));
    CHECK(kViewport / (kPixelsPerUnit * zoomedHeight(10.0F, 1.05F, true, kViewport, kPixelsPerUnit)) ==
          Approx(5.0F));
}

TEST_CASE("smoothZoom: reaches the goal without overshooting, in and out alike", "[scene][camera]") {
    f32 in = 1.0F;
    f32 inVelocity = 0.0F;
    f32 out = 1.0F;
    f32 outVelocity = 0.0F;
    f32 highest = 0.0F;
    f32 lowest = 10.0F;
    for (int step = 0; step < 600; ++step) {
        in = smoothZoom(in, 4.0F, inVelocity, 0.3F, 1.0F / 60.0F);
        out = smoothZoom(out, 0.25F, outVelocity, 0.3F, 1.0F / 60.0F);
        highest = std::max(highest, in);
        lowest = std::min(lowest, out);
        // Zooming in by 4 and out by 4 are mirrors of each other.
        CHECK(in * out == Approx(1.0F).margin(1e-3F));
    }
    CHECK(in == Approx(4.0F).margin(1e-3F));
    CHECK(out == Approx(0.25F).margin(1e-3F));
    CHECK(highest <= 4.0F + 1e-3F);
    CHECK(lowest >= 0.25F - 1e-3F);
}

TEST_CASE("smoothZoom: no smoothing goes straight to the goal", "[scene][camera]") {
    f32 velocity = 3.0F;
    CHECK(smoothZoom(1.0F, 2.5F, velocity, 0.0F, 0.016F) == 2.5F);
    CHECK(velocity == 0.0F);
}

TEST_CASE("cameraZoomSystem: a zoom eases to its goal and stays inside its limits", "[scene][camera]") {
    Scene scene("zoom");
    const ecs::Entity camera = scene.spawn();
    scene.add<CameraZoom>(camera, CameraZoom{.zoom = 1.0F, .min = 0.5F, .max = 3.0F, .smoothTime = 0.2F});

    runFrames(scene, 1, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current == Approx(1.0F));

    // A goal beyond the limit stops at the limit.
    scene.world().get<CameraZoom>(camera).zoom = 8.0F;
    runFrames(scene, 5, 1.0F / 60.0F);
    const f32 early = scene.world().get<CameraZoom>(camera).current;
    CHECK(early > 1.0F);
    CHECK(early < 3.0F);
    runFrames(scene, 300, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current == Approx(3.0F).margin(1e-3F));

    scene.world().get<CameraZoom>(camera).zoom = 0.01F;
    runFrames(scene, 300, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current == Approx(0.5F).margin(1e-3F));
}

TEST_CASE("cameraZoomSystem: the first frame starts at the goal and a pause holds the zoom",
          "[scene][camera]") {
    Scene scene("zoom");
    const ecs::Entity camera = scene.spawn();
    scene.add<CameraZoom>(camera, CameraZoom{.zoom = 2.0F, .smoothTime = 0.5F});

    runFrames(scene, 1, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current == Approx(2.0F));

    scene.world().get<CameraZoom>(camera).zoom = 1.0F;
    scene.time().setTimeScale(0.0F);
    runFrames(scene, 30, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current == Approx(2.0F));

    scene.time().setTimeScale(1.0F);
    runFrames(scene, 5, 1.0F / 60.0F);
    CHECK(scene.world().get<CameraZoom>(camera).current < 2.0F);
}
