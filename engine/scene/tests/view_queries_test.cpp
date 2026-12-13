// View queries (#618): which camera a pixel belongs to and the world point it shows, with split-screen, an
// inset on top of a full view, and the way back.

#include <teserra/scene/view_queries.hpp>

#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A camera showing 10 units vertically on the part `viewport` of the target.
ecs::Entity addCamera(Scene& scene, Vec2 position, Rect viewport, i32 order = 0) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{.position = {position, 0.0F}});
    scene.add<Camera>(
        camera,
        Camera{.projection = renderer::Orthographic{.height = 10.0F}, .viewport = viewport, .order = order});
    return camera;
}

// The frame of a 200 x 100 target.
const RenderExtraction& extract(Scene& scene) {
    RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = {200U, 100U};
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract);
    return extraction;
}

// The hit at `pixel`, which has to exist.
ViewPoint hitAt(const RenderExtraction& extraction, Vec2 pixel) {
    const auto hit = viewPointToWorld(extraction, pixel);
    REQUIRE(hit.has_value());
    return hit.value_or(ViewPoint{});
}

// The pixel of `world` in the view of `camera`, which has to exist.
Vec2 pixelOf(const RenderExtraction& extraction, ecs::Entity camera, Vec2 world) {
    const auto pixel = worldToViewPoint(extraction, camera, world);
    REQUIRE(pixel.has_value());
    return pixel.value_or(Vec2{0.0F});
}

constexpr Rect kLeft{.position = {0.0F, 0.0F}, .size = {0.5F, 1.0F}};
constexpr Rect kRight{.position = {0.5F, 0.0F}, .size = {0.5F, 1.0F}};

} // namespace

TEST_CASE("viewPointToWorld: each half of a split screen sees its own camera", "[scene][render][camera]") {
    Scene scene("split");
    const ecs::Entity left = addCamera(scene, {0.0F, 0.0F}, kLeft);
    const ecs::Entity right = addCamera(scene, {100.0F, 0.0F}, kRight);
    const RenderExtraction& extraction = extract(scene);

    // Each half is 100 x 100 pixels and shows 10 x 10 units.
    const ViewPoint onLeft = hitAt(extraction, {50.0F, 50.0F});
    CHECK(onLeft.camera == left);
    CHECK(onLeft.world.x == Approx(0.0F).margin(1e-3F));
    CHECK(onLeft.world.y == Approx(0.0F).margin(1e-3F));
    CHECK(onLeft.viewPixel.x == Approx(50.0F));

    // A quarter of the way in from the left and the top of the right half.
    const ViewPoint onRight = hitAt(extraction, {125.0F, 25.0F});
    CHECK(onRight.camera == right);
    CHECK(onRight.world.x == Approx(97.5F).margin(1e-3F));
    CHECK(onRight.world.y == Approx(2.5F).margin(1e-3F));
    CHECK(onRight.viewPixel.x == Approx(25.0F));
    CHECK(onRight.viewPixel.y == Approx(25.0F));
}

TEST_CASE("viewPointToWorld: nothing where no view is, and nothing before the first Extract",
          "[scene][render][camera]") {
    Scene scene("split");
    addCamera(scene, {0.0F, 0.0F}, kLeft);
    CHECK_FALSE(viewPointToWorld(scene.world().resource<RenderExtraction>(), {10.0F, 10.0F}).has_value());

    const RenderExtraction& extraction = extract(scene);
    CHECK(viewPointToWorld(extraction, {10.0F, 10.0F}).has_value());
    CHECK_FALSE(viewPointToWorld(extraction, {150.0F, 50.0F}).has_value()); // the right half is empty
    CHECK_FALSE(viewPointToWorld(extraction, {-1.0F, 50.0F}).has_value());
    CHECK_FALSE(
        viewPointToWorld(extraction, {100.0F, 50.0F}).has_value()); // the edge belongs to the next one
}

TEST_CASE("viewPointToWorld: an inset on top of a full view wins where they overlap",
          "[scene][render][camera]") {
    Scene scene("inset");
    const ecs::Entity main = addCamera(scene, {0.0F, 0.0F}, {.position = Vec2{0.0F}, .size = Vec2{1.0F}}, 0);
    const ecs::Entity minimap =
        addCamera(scene, {500.0F, 0.0F}, {.position = {0.75F, 0.0F}, .size = {0.25F, 0.5F}}, 5);
    const RenderExtraction& extraction = extract(scene);

    const ViewPoint outside = hitAt(extraction, {20.0F, 20.0F});
    CHECK(outside.camera == main);

    // The inset is 50 x 50 pixels at the top right; its middle is at pixel (175, 25).
    const ViewPoint inside = hitAt(extraction, {175.0F, 25.0F});
    CHECK(inside.camera == minimap);
    CHECK(inside.world.x == Approx(500.0F).margin(1e-3F));
    CHECK(inside.world.y == Approx(0.0F).margin(1e-3F));

    // Below the inset the full view is back.
    const ViewPoint below = hitAt(extraction, {175.0F, 75.0F});
    CHECK(below.camera == main);
}

TEST_CASE("worldToViewPoint: the way back, in the pixels of the whole target", "[scene][render][camera]") {
    Scene scene("split");
    addCamera(scene, {0.0F, 0.0F}, kLeft);
    const ecs::Entity right = addCamera(scene, {100.0F, 0.0F}, kRight);
    const RenderExtraction& extraction = extract(scene);

    const Vec2 pixel = pixelOf(extraction, right, {97.5F, 2.5F});
    CHECK(pixel.x == Approx(125.0F).margin(1e-3F));
    CHECK(pixel.y == Approx(25.0F).margin(1e-3F));

    // The round trip.
    const ViewPoint back = hitAt(extraction, pixel);
    CHECK(back.camera == right);
    CHECK(back.world.x == Approx(97.5F).margin(1e-3F));
    CHECK(back.world.y == Approx(2.5F).margin(1e-3F));

    // A point outside the view is still placed, outside the half.
    const Vec2 far = pixelOf(extraction, right, {200.0F, 0.0F});
    CHECK(far.x > 200.0F);

    // A camera with no view has no pixel.
    const ecs::Entity other = scene.spawn();
    CHECK_FALSE(worldToViewPoint(extraction, other, {0.0F, 0.0F}).has_value());
}
