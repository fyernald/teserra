// Parallax layers (#618): where a layer sits is a pure function of the view, and the system puts every layer
// there, with the zoom and limits of its camera.

#include <teserra/scene/parallax.hpp>

#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

ecs::Entity addCamera(Scene& scene, Vec2 position) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{.position = {position, 0.0F}});
    scene.add<Camera>(camera, Camera{.projection = renderer::Orthographic{.height = 10.0F}});
    return camera;
}

ecs::Entity addLayer(Scene& scene, ParallaxLayer layer) {
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = {0.0F, 0.0F, -5.0F}});
    scene.add<ParallaxLayer>(entity, layer);
    return entity;
}

Vec2 positionOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Transform>(entity).position2D();
}

} // namespace

TEST_CASE("parallaxPosition: a layer scrolls on the screen by its factor of the camera's movement",
          "[scene][camera][parallax]") {
    const ParallaxLayer half{.factor = {0.5F, 0.5F}, .origin = {3.0F, -1.0F}};
    // Where the layer is seen from the view: its position minus the view's.
    const auto seen = [&](Vec2 view) { return parallaxPosition(view, half) - view; };

    // The camera moves 10 to the right and 4 up: the picture moves 5 and 2 the other way on the screen.
    const Vec2 start = seen({0.0F, 0.0F});
    const Vec2 end = seen({10.0F, 4.0F});
    CHECK(end.x - start.x == Approx(-5.0F));
    CHECK(end.y - start.y == Approx(-2.0F));

    // A factor of 1 is an ordinary part of the world, 0 stays on the screen.
    const ParallaxLayer world{.factor = {1.0F, 1.0F}, .origin = {3.0F, -1.0F}};
    CHECK(parallaxPosition({40.0F, 7.0F}, world).x == Approx(3.0F));
    CHECK(parallaxPosition({40.0F, 7.0F}, world).y == Approx(-1.0F));
    const ParallaxLayer pinned{.factor = {0.0F, 0.0F}, .origin = {3.0F, -1.0F}};
    CHECK(parallaxPosition({40.0F, 7.0F}, pinned).x == Approx(43.0F));
    CHECK(parallaxPosition({40.0F, 7.0F}, pinned).y == Approx(6.0F));
}

TEST_CASE("parallaxPosition: a repeating layer looks the same and stays within half a repeat of the view",
          "[scene][camera][parallax]") {
    const ParallaxLayer layer{.factor = {0.3F, 1.0F}, .origin = {2.0F, 0.0F}, .repeat = {16.0F, 0.0F}};
    for (int step = -274; step <= 274; ++step) {
        const f32 view = static_cast<f32>(step) * 0.73F;
        const Vec2 position = parallaxPosition({view, 5.0F}, layer);
        // Seen from the view it is within half a repeat, so a picture a view wide plus half a repeat
        // to each side never shows a gap.
        const f32 seen = position.x - view;
        INFO("view " << view);
        CHECK(std::abs(seen) <= 8.0F + 1e-3F);
        // And it is where the layer without a repeat would be, up to whole repeats.
        const f32 unwrapped = layer.origin.x - (layer.factor.x * view);
        const f32 repeats = (seen - unwrapped) / 16.0F;
        CHECK(repeats == Approx(std::round(repeats)).margin(1e-3F));
        // The axis that does not repeat is the plain one.
        CHECK(position.y == Approx(layer.origin.y));
    }
}

TEST_CASE("parallaxPosition: the picture moves smoothly while the entity jumps by a repeat",
          "[scene][camera][parallax]") {
    const ParallaxLayer layer{.factor = {0.5F, 0.5F}, .repeat = {10.0F, 10.0F}};
    Vec2 before = parallaxPosition({0.0F, 0.0F}, layer) - Vec2{0.0F};
    for (int step = 1; step <= 400; ++step) {
        const Vec2 view{static_cast<f32>(step) * 0.25F, 0.0F};
        const Vec2 now = parallaxPosition(view, layer) - view;
        // The seen position moves 0.125 a step, or jumps back by exactly one repeat.
        const f32 change = now.x - before.x;
        const bool smooth = change == Approx(-0.125F).margin(1e-3F);
        const bool wrapped = change == Approx(-0.125F + 10.0F).margin(1e-3F);
        CHECK((smooth || wrapped));
        before = now;
    }
}

TEST_CASE("parallaxSystem: a layer follows its camera", "[scene][camera][parallax]") {
    Scene scene("parallax");
    const ecs::Entity camera = addCamera(scene, {20.0F, 6.0F});
    const ecs::Entity layer = addLayer(scene, {.factor = {0.5F, 0.0F}, .origin = {1.0F, 2.0F}});

    scene.run(ecs::Phase::PostUpdate);
    // x: 1 + 20 * 0.5; y: 2 + 6 * 1 (it stays on the screen); z is the game's.
    CHECK(positionOf(scene, layer).x == Approx(11.0F));
    CHECK(positionOf(scene, layer).y == Approx(8.0F));
    CHECK(scene.world().get<Transform>(layer).position.z == -5.0F);

    scene.world().get<Transform>(camera).position.x = -4.0F;
    scene.run(ecs::Phase::PostUpdate);
    CHECK(positionOf(scene, layer).x == Approx(-1.0F));
}

TEST_CASE("parallaxSystem: a layer names its camera, and a gone camera leaves it where it is",
          "[scene][camera][parallax]") {
    Scene scene("parallax");
    addCamera(scene, {10.0F, 0.0F});
    const ecs::Entity second = addCamera(scene, {100.0F, 0.0F});
    const ecs::Entity layer = addLayer(scene, {.camera = second, .factor = {0.0F, 0.0F}});

    scene.run(ecs::Phase::PostUpdate);
    CHECK(positionOf(scene, layer).x == Approx(100.0F));

    scene.world().get<Transform>(second).position.x = 50.0F;
    scene.world().destroy(second);
    scene.run(ecs::Phase::PostUpdate);
    CHECK(positionOf(scene, layer).x == Approx(100.0F));
}

TEST_CASE("parallaxSystem: a layer stops with a camera held by its limits and a zoom",
          "[scene][camera][parallax]") {
    Scene scene("parallax");
    // A 200 x 100 target and a height of 10 at zoom 2: the view is 10 x 5, half 5 x 2.5.
    const ecs::Entity camera = addCamera(scene, {40.0F, -3.0F});
    scene.add<CameraLimits>(camera, CameraLimits{.min = {-20.0F, -10.0F}, .max = {20.0F, 10.0F}});
    scene.add<CameraZoom>(camera, CameraZoom{.zoom = 2.0F, .current = 2.0F});
    const ecs::Entity layer = addLayer(scene, {.factor = {0.0F, 0.0F}});

    // The first frame has no target size yet, so the layer follows the camera's position as it is.
    scene.run(ecs::Phase::PostUpdate);
    CHECK(positionOf(scene, layer).x == Approx(40.0F));

    // Then the App has set it: the view is held at 20 - 5, and so is the layer.
    scene.world().resource<RenderExtraction>().targetSize = {200U, 100U};
    scene.run(ecs::Phase::PostUpdate);
    CHECK(positionOf(scene, layer).x == Approx(15.0F));
    CHECK(positionOf(scene, layer).y == Approx(-3.0F));

    // It is the center that the extraction draws.
    scene.run(ecs::Phase::Extract);
    const RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].camera.position.x == Approx(positionOf(scene, layer).x));
    CHECK(extraction.packet.views[0].camera.position.y == Approx(positionOf(scene, layer).y));
}
