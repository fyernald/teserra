// Render extraction: cameras become views, visible sprites become draw items, sprites outside every view's
// 3D bounds are culled, cameras with a render target get its size, deformed sprites become meshes of their
// grids, and a steady-state Extract of 10 000 sprites allocates nothing.

#include <teserra/scene/render_extraction.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/renderer/post_process.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/collision_debug.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/skinning.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/view_queries.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// A camera at the origin showing 10 world units vertically; with a 200 x 100 target, x in [-10, 10] and
// y in [-5, 5].
ecs::Entity addCamera(Scene& scene, Vec3 position = Vec3{0.0F}, i32 order = 0) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{.position = position});
    scene.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}, .order = order});
    return camera;
}

// A 1x1 texture on a null device, shared by the tests' sprites: a sprite without a ready texture is not
// drawn.
struct TestTextures {
    TestTextures() {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        white = registry.load<renderer::Texture>(
            "test://white", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });
    }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<renderer::Texture> white;
};

const assets::Asset<renderer::Texture>& testTexture() {
    static const TestTextures kTextures;
    return kTextures.white;
}

// A sprite at `position`; one without a texture gets testTexture().
ecs::Entity addSprite(Scene& scene, Vec3 position, SpriteRenderer sprite = {}) {
    if (sprite.texture.isNull() && sprite.renderTarget.isNull()) {
        sprite.texture = testTexture();
    }
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = position});
    scene.add<SpriteRenderer>(entity, sprite);
    return entity;
}

// A frame's PostUpdate (GlobalTransforms) and Extract.
RenderExtraction& extract(Scene& scene, UVec2 targetSize = {200U, 100U}) {
    RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = targetSize;
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract);
    return extraction;
}

} // namespace

TEST_CASE("Render extraction: every scene has the resource and the system", "[scene][render]") {
    Scene level("level");
    CHECK(level.world().hasResource<RenderExtraction>());
    // The shapes and skinning add their meshes to what the render extraction found.
    CHECK(level.systems().order(ecs::Phase::Extract) ==
          std::vector<std::string_view>{kRenderExtractionSystemName, kShapeExtractionSystemName,
                                        kSkinningSystemName});
    CHECK(ecs::componentName<Camera>() == "Camera");
    CHECK(ecs::componentName<SpriteRenderer>() == "SpriteRenderer");
}

TEST_CASE("Render extraction: view bounds of an orthographic camera", "[scene][render]") {
    const Camera camera{.projection = Orthographic{.height = 10.0F, .nearPlane = -1.0F, .farPlane = 3.0F}};
    const Mat4 world = Transform{.position = {4.0F, 2.0F, 0.0F}}.matrix();
    const Aabb bounds = viewBounds(renderer::cameraData(camera, world, UVec2{200U, 100U}));
    CHECK(bounds.min.x == Catch::Approx(-6.0F));
    CHECK(bounds.max.x == Catch::Approx(14.0F));
    CHECK(bounds.min.y == Catch::Approx(-3.0F));
    CHECK(bounds.max.y == Catch::Approx(7.0F));
    // The camera looks down -Z: the near plane is at z = 1, the far one at z = -3.
    CHECK(bounds.min.z == Catch::Approx(-3.0F));
    CHECK(bounds.max.z == Catch::Approx(1.0F));
}

TEST_CASE("Render extraction: view bounds of a perspective camera contain its frustum", "[scene][render]") {
    const Camera camera{
        .projection = Perspective{.fovYRadians = math::radians(90.0F), .nearPlane = 1.0F, .farPlane = 10.0F}};
    const Aabb bounds = viewBounds(renderer::cameraData(camera, Mat4{1.0F}, UVec2{100U, 100U}));
    // 90 degrees: the far plane at z = -10 is 20 units wide and tall.
    CHECK(bounds.min.x == Catch::Approx(-10.0F));
    CHECK(bounds.max.y == Catch::Approx(10.0F));
    CHECK(bounds.min.z == Catch::Approx(-10.0F));
    CHECK(bounds.max.z == Catch::Approx(-1.0F));
}

TEST_CASE("Render extraction: sprite bounds follow the pivot, size and transform", "[scene][render]") {
    SpriteRenderer sprite{.size = {2.0F, 1.0F}, .pivot = {0.0F, 0.0F}}; // pivot at the top-left corner
    Aabb bounds = spriteBounds(sprite, Mat4{1.0F});
    CHECK(bounds.min == Vec3{0.0F, -1.0F, 0.0F});
    CHECK(bounds.max == Vec3{2.0F, 0.0F, 0.0F});

    sprite.pivot = Vec2{0.5F};
    Transform transform{.position = {10.0F, 0.0F, 3.0F}};
    transform.setRotation2D(math::radians(90.0F)); // the 2 x 1 quad stands up: 1 wide, 2 tall
    bounds = spriteBounds(sprite, transform.matrix());
    CHECK(bounds.min.x == Catch::Approx(9.5F));
    CHECK(bounds.max.x == Catch::Approx(10.5F));
    CHECK(bounds.min.y == Catch::Approx(-1.0F));
    CHECK(bounds.max.y == Catch::Approx(1.0F));
    CHECK(bounds.min.z == Catch::Approx(3.0F));
}

TEST_CASE("Render extraction: CameraLimits keep the view inside the rectangle, not the Transform",
          "[scene][render][camera]") {
    Scene level("limits");
    // 200 x 100 target at a height of 10: the view is 20 x 10, half 10 x 5.
    const ecs::Entity camera = addCamera(level, Vec3{29.0F, -3.0F, 0.0F});
    level.add<CameraLimits>(camera, CameraLimits{.min = {-20.0F, -10.0F}, .max = {20.0F, 10.0F}});

    const RenderExtraction& extraction = extract(level);

    REQUIRE(extraction.packet.views.size() == 1);
    const auto position = extraction.packet.views[0].camera.position;
    CHECK(position.x == Catch::Approx(10.0F)); // 20 - half the view's width
    CHECK(position.y == Catch::Approx(-3.0F)); // inside on y already
    CHECK(level.world().get<Transform>(camera).position.x == 29.0F);

    // A view wider than the rectangle is centered on it.
    level.world().get<CameraLimits>(camera) = CameraLimits{.min = {-5.0F, -10.0F}, .max = {5.0F, 10.0F}};
    const RenderExtraction& wider = extract(level);
    CHECK(wider.packet.views[0].camera.position.x == Catch::Approx(0.0F));
}

TEST_CASE("Render extraction: CameraZoom changes how much the view shows, not the Camera",
          "[scene][render][camera]") {
    Scene level("zoom");
    // 200 x 100 target at a height of 10: the view is 20 x 10.
    const ecs::Entity camera = addCamera(level);
    level.add<CameraZoom>(camera, CameraZoom{.zoom = 2.0F, .current = 2.0F});

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.viewBounds.size() == 1);
    CHECK(extraction.viewBounds[0].max.y - extraction.viewBounds[0].min.y == Catch::Approx(5.0F));
    CHECK(extraction.viewBounds[0].max.x - extraction.viewBounds[0].min.x == Catch::Approx(10.0F));
    CHECK(std::get<Orthographic>(level.world().get<Camera>(camera).projection).height == 10.0F);

    SECTION("the limits use the zoomed view") {
        // The zoomed view is 10 x 5, half 5 x 2.5; the camera at x = 29 is held at 20 - 5.
        level.world().get<Transform>(camera).position = Vec3{29.0F, 0.0F, 0.0F};
        level.add<CameraLimits>(camera, CameraLimits{.min = {-20.0F, -10.0F}, .max = {20.0F, 10.0F}});
        const RenderExtraction& limited = extract(level);
        CHECK(limited.packet.views[0].camera.position.x == Catch::Approx(15.0F));
    }
    SECTION("whole pixels need a PixelSnap, then the view shows a whole number of pixels a texel") {
        level.world().get<CameraZoom>(camera).wholePixels = true;
        level.world().get<CameraZoom>(camera).current = 1.3F;
        // Without PixelSnap the zoom is plain: 10 / 1.3.
        const RenderExtraction& plain = extract(level);
        CHECK(plain.viewBounds[0].max.y - plain.viewBounds[0].min.y == Catch::Approx(10.0F / 1.3F));

        level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 16.0F});
        // 100 pixels over 10 units at 16 texels a unit is 0.625 pixels a texel at zoom 1: 0.8125 rounds
        // to 1, so the view shows 100 / 16 = 6.25 units.
        const RenderExtraction& snapped = extract(level);
        CHECK(snapped.viewBounds[0].max.y - snapped.viewBounds[0].min.y == Catch::Approx(6.25F));
    }
}

TEST_CASE("Render extraction: the accessibility settings scale shake and flashes and switch lens effects off",
          "[scene][render][accessibility]") {
    Scene level("accessibility");
    const ecs::Entity camera = addCamera(level);
    level.add<CameraShake>(camera,
                           CameraShake{.trauma = 1.0F, .maxOffset = 1.0F, .maxRoll = 0.0F, .time = 0.35F});
    addSprite(level, {0.0F, 0.0F, 0.0F}, {.flash = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.8F}});
    renderer::PostProcess post;
    post.aberration = {.enabled = true, .offset = 4.0F};
    post.distortion.enabled = true;
    post.bloom.enabled = true;
    level.world().resource<renderer::PostProcess>() = post;

    // The defaults change nothing.
    const RenderExtraction& full = extract(level);
    const Vec3 shakenPosition = full.packet.views[0].camera.position;
    CHECK(shakenPosition != Vec3{0.0F});
    CHECK(full.packet.sprites[0].flash.a == Catch::Approx(0.8F));
    CHECK(full.packet.post.aberration.enabled);
    CHECK(full.packet.post.distortion.enabled);

    // Half the shake moves the view half as far; no lens effects; the flash at its share.
    level.world().resource<AccessibilitySettings>() = {.shake = 0.5F, .flash = 0.5F, .lensEffects = false};
    const RenderExtraction& reduced = extract(level);
    CHECK(Vec3{reduced.packet.views[0].camera.position}.x == Catch::Approx(shakenPosition.x * 0.5F));
    CHECK(Vec3{reduced.packet.views[0].camera.position}.y == Catch::Approx(shakenPosition.y * 0.5F));
    CHECK(reduced.packet.sprites[0].flash.a == Catch::Approx(0.4F));
    CHECK_FALSE(reduced.packet.post.aberration.enabled);
    CHECK_FALSE(reduced.packet.post.distortion.enabled);
    CHECK(reduced.packet.post.bloom.enabled); // not a lens effect

    // The preset: the view does not move at all, whatever the trauma.
    level.world().resource<AccessibilitySettings>() = AccessibilitySettings::reducedMotion();
    const RenderExtraction& still = extract(level);
    CHECK(Vec3{still.packet.views[0].camera.position} == Vec3{0.0F});
    CHECK(still.packet.sprites[0].flash.a == Catch::Approx(0.2F));
    // The game's own components are as they were.
    CHECK(level.world().get<CameraShake>(camera).trauma == 1.0F);
}

TEST_CASE("Render extraction: without post effects the scene's effects are left out, fades and color vision "
          "stay",
          "[scene][render][post]") {
    Scene level("post");
    addCamera(level);
    renderer::PostProcess post;
    post.bloom.enabled = true;
    post.colorGrade.enabled = true;
    post.vignette.enabled = true;
    post.aberration = {.enabled = true, .offset = 4.0F};
    post.distortion.enabled = true;
    post.colorVision.enabled = true;
    post.fade.amount = 0.5F;
    level.world().resource<renderer::PostProcess>() = post;

    level.world().resource<RenderExtraction>().postEffects = false;
    const RenderExtraction& plain = extract(level);
    CHECK_FALSE(plain.packet.post.bloom.enabled);
    CHECK_FALSE(plain.packet.post.colorGrade.enabled);
    CHECK_FALSE(plain.packet.post.vignette.enabled);
    CHECK_FALSE(plain.packet.post.aberration.enabled);
    CHECK_FALSE(plain.packet.post.distortion.enabled);
    CHECK(plain.packet.post.colorVision.enabled);
    CHECK(plain.packet.post.fade.amount == 0.5F);
    // The scene's own settings are as they were.
    CHECK(level.world().resource<renderer::PostProcess>().bloom.enabled);

    level.world().resource<RenderExtraction>().postEffects = true;
    const RenderExtraction& full = extract(level);
    CHECK(full.packet.post.bloom.enabled);
    CHECK(full.packet.post.vignette.enabled);
}

TEST_CASE("Render extraction: cameras become views and visible sprites draw items", "[scene][render]") {
    Scene level("level");
    level.time().advance(0.25F, 0.01F);
    addCamera(level, Vec3{0.0F}, 3);
    const assets::Asset<renderer::Texture>& texture = testTexture();
    const ecs::Entity first = addSprite(level, {1.0F, 2.0F, 0.0F},
                                        {.texture = texture,
                                         .uv = {.min = {0.0F, 0.5F}, .max = {0.5F, 1.0F}},
                                         .size = {2.0F, 3.0F},
                                         .pivot = {0.5F, 1.0F},
                                         .tint = {.r = 1.0F, .g = 0.5F, .b = 0.25F, .a = 1.0F},
                                         .blend = SpriteBlend::Additive,
                                         .layer = 10,
                                         .sortDepth = -2.0F});
    addSprite(level, {50.0F, 0.0F, 0.0F});                    // outside the view
    addSprite(level, {10.4F, 0.0F, 0.0F});                    // 0.1 inside its right edge
    addSprite(level, {0.0F, 0.0F, 0.0F}, {.visible = false}); // hidden
    const ecs::Entity cameraless = level.spawn();             // a camera without a transform
    level.add<Camera>(cameraless);

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].order == 3);
    CHECK(extraction.packet.views[0].camera.time == Catch::Approx(0.25F));
    CHECK(extraction.viewBounds.size() == 1);
    CHECK(extraction.culledSprites == 1);
    REQUIRE(extraction.packet.sprites.size() == 2);

    const renderer::SpriteDrawItem& item = extraction.packet.sprites[0];
    CHECK(item.world == Transform{.position = {1.0F, 2.0F, 0.0F}}.matrix());
    CHECK(item.texture == texture.get().handle());
    CHECK(item.uv.min == Vec2{0.0F, 0.5F});
    CHECK(item.size == Vec2{2.0F, 3.0F});
    CHECK(item.pivot == Vec2{0.5F, 1.0F});
    CHECK(item.tint.g == 0.5F);
    CHECK(item.blend == SpriteBlend::Additive);
    CHECK(item.layer == 10);
    CHECK(item.sortDepth == -2.0F);

    // The next Extract starts over: hiding the first sprite leaves only the one at the edge.
    level.world().get<SpriteRenderer>(first).visible = false;
    const RenderExtraction& next = extract(level);
    CHECK(next.packet.views.size() == 1);
    CHECK(next.packet.sprites.size() == 1);
    CHECK(next.culledSprites == 1);
}

TEST_CASE("Render extraction: a tool's view replaces the cameras and leaves them as they are",
          "[scene][render][tool_view]") {
    Scene level("level");
    const ecs::Entity camera = addCamera(level, Vec3{0.0F}, 3);
    const renderer::RenderTargetHandle minimap{1, 1};
    const ecs::Entity mapCamera = level.spawn();
    level.add<Transform>(mapCamera);
    level.add<Camera>(mapCamera, Camera{.target = minimap});
    addSprite(level, {0.0F, 0.0F, 0.0F});   // seen by the scene's camera only
    addSprite(level, {100.0F, 0.0F, 0.0F}); // seen by the tool's only
    const ecs::Entity button = level.spawn();
    level.add<UiRect>(button, UiRect::anchored({0.0F, 0.0F}, {10.0F, 10.0F}, {50.0F, 20.0F}));
    level.add<SpriteRenderer>(button, SpriteRenderer{.texture = testTexture()});
    level.world().resource<UiScreen>().outputSize = {200U, 100U};
    const Camera before = level.world().get<Camera>(camera);

    RenderExtraction& extraction = level.world().resource<RenderExtraction>();
    extraction.toolView =
        ToolView{.camera = Camera{.projection = Orthographic{.height = 4.0F}, .order = 7, .target = minimap},
                 .world = Transform{.position = {100.0F, 0.0F, 0.0F}}.matrix()};
    extract(level);
    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].order == 7);
    CHECK(extraction.packet.views[0].target.isNull()); // into the main scene target
    CHECK(extraction.packet.views[0].camera.viewportSize == Vec2{200.0F, 100.0F});
    CHECK(extraction.viewCameras == std::vector<ecs::Entity>{ecs::Entity{}});
    REQUIRE(extraction.packet.sprites.size() == 1);
    CHECK(extraction.packet.sprites[0].world[3].x == 100.0F);
    CHECK(extraction.packet.uiSprites.empty()); // the game's UI is not over the tool's view
    CHECK(std::get<Orthographic>(level.world().get<Camera>(camera).projection).height == 10.0F);
    CHECK(level.world().get<Camera>(camera).order == before.order);

    // A point of the view is in the tool's world, with no camera entity.
    const std::optional<ViewPoint> found = viewPointToWorld(extraction, {100.0F, 50.0F});
    REQUIRE(found.has_value());
    const ViewPoint point = found.value_or(ViewPoint{.camera = camera});
    CHECK(point.camera == ecs::Entity{});
    CHECK(point.world.x == Catch::Approx(100.0F));

    extraction.toolView->showUi = true;
    extract(level);
    CHECK_FALSE(extraction.packet.uiSprites.empty());

    extraction.toolView.reset();
    extract(level);
    CHECK(extraction.packet.views.size() == 1); // the map camera has no target here: left out
    CHECK(extraction.viewCameras == std::vector<ecs::Entity>{camera});
}

TEST_CASE("Render extraction: RenderLayers and a camera's layer mask reach the frame packet",
          "[scene][render][layers]") {
    Scene level("level");
    const ecs::Entity camera = addCamera(level, Vec3{0.0F}, 0);
    level.world().get<Camera>(camera).layerMask = renderLayer(0) | renderLayer(3);
    addSprite(level, {0.0F, 0.0F, 0.0F});
    const ecs::Entity ghost = addSprite(level, {1.0F, 0.0F, 0.0F});
    level.add<RenderLayers>(ghost, RenderLayers{.mask = renderLayer(3)});
    const ecs::Entity flag = addSprite(level, {2.0F, 0.0F, 0.0F});
    level.add<SpriteDeform>(flag, SpriteDeform{});
    level.add<RenderLayers>(flag, RenderLayers{.mask = renderLayer(2)});

    const RenderExtraction& extraction = extract(level);

    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].layerMask == 0b1001U);
    REQUIRE(extraction.packet.sprites.size() == 2);
    CHECK(extraction.packet.sprites[0].renderLayers == renderer::kDefaultRenderLayers);
    CHECK(extraction.packet.sprites[1].renderLayers == 0b1000U);
    REQUIRE(extraction.packet.meshes.size() == 1); // the deformed sprite
    CHECK(extraction.packet.meshes[0].renderLayers == 0b0100U);
    CHECK(renderLayer(31) == 0x80000000U);
    CHECK(renderLayer(32) == 0U);
    CHECK(renderLayersOf(nullptr) == renderer::kDefaultRenderLayers);
}

TEST_CASE("Render extraction: a sprite's draw item samples its texture as the texture says",
          "[scene][render][sampling]") {
    constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const assets::TextureSampling rope{.filter = assets::TextureFilter::Nearest,
                                       .wrap = assets::TextureWrap::Repeat};
    const assets::Asset<renderer::Texture> chain =
        registry.load<renderer::Texture>("test://chain", [&]() -> Result<renderer::Texture> {
            TESERRA_TRY_ASSIGN(renderer::Texture texture, renderer::Texture::create(*device, {1, 1}, kWhite));
            texture.setSampling(rope);
            return texture;
        });
    const assets::Asset<renderer::Texture> plain = registry.load<renderer::Texture>(
        "test://plain", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });
    Scene level("level");
    addCamera(level);
    addSprite(level, {0.0F, 0.0F, 0.0F}, {.texture = chain});
    addSprite(level, {1.0F, 0.0F, 0.0F}, {.texture = chain});
    addSprite(level, {2.0F, 0.0F, 0.0F}, {.texture = plain});
    level.add<SpriteDeform>(addSprite(level, {3.0F, 0.0F, 0.0F}, {.texture = chain}), SpriteDeform{});

    const RenderExtraction& extraction = extract(level);

    REQUIRE(extraction.packet.sprites.size() == 3);
    CHECK(extraction.packet.sprites[0].sampling == rope);
    CHECK(extraction.packet.sprites[1].sampling == rope); // the texture remembered from the sprite before
    CHECK(extraction.packet.sprites[2].sampling == assets::TextureSampling{});
    REQUIRE(extraction.packet.meshes.size() == 1); // the deformed sprite
    CHECK(extraction.packet.meshes[0].sampling == rope);
}

TEST_CASE("Render extraction: sprites of two registries keep their own textures", "[scene][render]") {
    // Two registries number their slots alike, so the texture remembered from the sprite before must be the
    // same asset, not only the same slot.
    constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry game;
    assets::AssetRegistry tools;
    const assets::Asset<renderer::Texture> hero = game.load<renderer::Texture>(
        "test://hero", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });
    const assets::Asset<renderer::Texture> gizmo = tools.load<renderer::Texture>(
        "test://gizmo", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });
    REQUIRE(hero.handle() == gizmo.handle());
    REQUIRE(hero.get().handle() != gizmo.get().handle());
    Scene level("level");
    addCamera(level);
    addSprite(level, {0.0F, 0.0F, 0.0F}, {.texture = hero});
    addSprite(level, {1.0F, 0.0F, 0.0F}, {.texture = gizmo});
    addSprite(level, {2.0F, 0.0F, 0.0F}, {.texture = hero});

    const RenderExtraction& extraction = extract(level);

    REQUIRE(extraction.packet.sprites.size() == 3);
    CHECK(extraction.packet.sprites[0].texture == hero.get().handle());
    CHECK(extraction.packet.sprites[1].texture == gizmo.get().handle());
    CHECK(extraction.packet.sprites[2].texture == hero.get().handle());
}

TEST_CASE("Render extraction: PixelSnap draws sprites and cameras on whole art pixels", "[scene][render]") {
    Scene level("level");
    const ecs::Entity camera = addCamera(level, {0.53F, -0.27F, 0.0F});
    // 1 x 1 with the pivot in the middle: the corner at x - 0.5 lands on a 1/16 step.
    const ecs::Entity centered = addSprite(level, {1.03F, 2.0F, 0.0F});
    // 3/16 wide with the pivot at the bottom-left: the corner is the position itself.
    addSprite(level, {-2.01F, 0.97F, 0.0F}, {.size = {0.1875F, 0.1875F}, .pivot = {0.0F, 1.0F}});

    SECTION("without the resource, nothing moves") {
        const RenderExtraction& extraction = extract(level);
        CHECK(extraction.packet.sprites[0].world[3].x == Catch::Approx(1.03F));
        CHECK(extraction.packet.views[0].camera.position.x == Catch::Approx(0.53F));
    }
    SECTION("with it, the packet is snapped and the Transforms stay exact") {
        level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 16.0F});
        const RenderExtraction& extraction = extract(level);
        REQUIRE(extraction.packet.sprites.size() == 2);
        const Mat4& first = extraction.packet.sprites[0].world;
        CHECK(first[3].x == Catch::Approx(1.0F)); // corner 0.53 -> 0.5
        CHECK(first[3].y == Catch::Approx(2.0F)); // corner 1.5 stays
        const Mat4& second = extraction.packet.sprites[1].world;
        CHECK(second[3].x == Catch::Approx(-2.0F)); // -32.16 px -> -32 px
        CHECK(second[3].y == Catch::Approx(1.0F));  // 15.52 px -> 16 px
        const renderer::CameraData& view = extraction.packet.views[0].camera;
        CHECK(view.position.x == Catch::Approx(0.5F));   // 8.48 px -> 8 px
        CHECK(view.position.y == Catch::Approx(-0.25F)); // -4.32 px -> -4 px
        CHECK(level.world().get<Transform>(centered).position.x == Catch::Approx(1.03F));
        CHECK(level.world().get<Transform>(camera).position.x == Catch::Approx(0.53F));
    }
    SECTION("perspective cameras are left alone") {
        level.world().get<Camera>(camera).projection = Perspective{};
        level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 16.0F});
        level.world().get<Transform>(camera).position.z = 20.0F;
        const RenderExtraction& extraction = extract(level);
        CHECK(extraction.packet.views[0].camera.position.x == Catch::Approx(0.53F));
    }
}

TEST_CASE("Render extraction: a sprite seen by any camera is kept", "[scene][render]") {
    Scene level("level");
    addCamera(level);
    addCamera(level, {100.0F, 0.0F, 0.0F}, 1);
    addSprite(level, {100.0F, 0.0F, 0.0F}); // only the second camera sees it
    addSprite(level, {50.0F, 0.0F, 0.0F});  // neither does

    const RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.views.size() == 2);
    CHECK(extraction.packet.sprites.size() == 1);
    CHECK(extraction.culledSprites == 1);
}

TEST_CASE("Render extraction: nothing without a target or a camera", "[scene][render]") {
    Scene level("level");
    addSprite(level, {0.0F, 0.0F, 0.0F});
    SECTION("no camera") {
        const RenderExtraction& extraction = extract(level);
        CHECK(extraction.packet.views.empty());
        CHECK(extraction.packet.sprites.empty());
    }
    SECTION("a zero-sized target, e.g. a minimized window") {
        addCamera(level);
        CHECK(extract(level).packet.sprites.size() == 1);
        const RenderExtraction& extraction = extract(level, UVec2{0U, 100U});
        CHECK(extraction.packet.views.empty());
        CHECK(extraction.packet.sprites.empty());
    }
}

TEST_CASE("Render extraction: a sprite without a ready texture is not drawn", "[scene][render]") {
    Scene level("level");
    addCamera(level);
    const ecs::Entity entity = level.spawn();
    level.add<Transform>(entity);
    level.add<SpriteRenderer>(entity); // a null texture and no render target

    const RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.sprites.empty());
    CHECK(extraction.culledSprites == 0);
}

TEST_CASE("SpriteRenderer: keeps its texture loaded while it shows it", "[scene][render]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    Scene level("level");
    addCamera(level);
    const ecs::Entity entity = level.spawn();
    level.add<Transform>(entity);
    {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        level.add<SpriteRenderer>(
            entity, SpriteRenderer{.texture = registry.load<renderer::Texture>("game://hero", [&] {
                return renderer::Texture::create(*device, {1, 1}, kWhite);
            })});
    } // the game's own handle is gone

    registry.endFrame(); // unloads assets nothing refers to
    CHECK(level.world().get<SpriteRenderer>(entity).texture.isLoaded());
    CHECK(extract(level).packet.sprites.size() == 1);

    level.world().destroy(entity);
    registry.endFrame();
    CHECK(registry.size() == 0); // the last reference went with the entity
}

TEST_CASE("Render extraction: entities spawned this frame are drawn this frame", "[scene][render]") {
    Scene level("level");
    addCamera(level);
    level.systems().add(ecs::Phase::Update, "spawn", [](ecs::SystemContext& ctx) {
        const ecs::Entity entity = ctx.commands().create();
        ctx.commands().add<Transform>(entity);
        ctx.commands().add<SpriteRenderer>(entity, SpriteRenderer{.texture = testTexture()});
    });
    level.run(ecs::Phase::Update);
    CHECK(extract(level).packet.sprites.size() == 1);
}

TEST_CASE("Render extraction: 10 000 sprites in steady state allocate nothing",
          "[scene][render][allocation]") {
    Scene level("level");
    addCamera(level);
    constexpr int kSide = 100; // a 100 x 100 grid over [-10, 10] x [-10, 10]: half is outside the view
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            addSprite(level,
                      {(static_cast<f32>(x) * 0.2F) - 10.0F, (static_cast<f32>(y) * 0.2F) - 10.0F, 0.0F},
                      {.size = Vec2{0.1F}});
        }
    }
    static_cast<void>(extract(level)); // warm-up: GlobalTransforms are added, vectors grow
    static_cast<void>(extract(level));

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        static_cast<void>(extract(level));
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    const RenderExtraction& extraction = level.world().resource<RenderExtraction>();
    CHECK(extraction.packet.sprites.size() + extraction.culledSprites == usize{kSide} * kSide);
    CHECK(extraction.culledSprites > 4000);
}

TEST_CASE("Render extraction: debug lines drawn by systems go into the packet for one frame",
          "[scene][render][debug]") {
    Scene level("level");
    addCamera(level);
    level.systems()
        .add(ecs::Phase::Update, "draw_debug",
             [](ecs::SystemContext& ctx) {
                 ctx.resource<renderer::DebugDrawList>().cross(
                     {0.0F, 0.0F, 0.0F}, 1.0F, Color{.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F});
             })
        .writesResource<renderer::DebugDrawList>();
    level.run(ecs::Phase::Update);

    const RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.debugLines.size() == (renderer::kDebugDrawCompiled ? 6U : 0U));
    CHECK(level.world().resource<renderer::DebugDrawList>().vertices().empty()); // cleared for the next frame

    CHECK(extract(level).packet.debugLines.empty()); // nothing drawn this frame

    // Without a target (minimized), the lines are dropped, not kept for later.
    level.run(ecs::Phase::Update);
    CHECK(extract(level, UVec2{0U}).packet.debugLines.empty());
    CHECK(level.world().resource<renderer::DebugDrawList>().vertices().empty());
}

TEST_CASE("Render extraction: lines under the scene go into their own list of the packet for one frame",
          "[scene][render][debug]") {
    Scene level("level");
    addCamera(level);
    const Color green{.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F};
    level.world().resource<renderer::DebugUnderlay>().lines.line({0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F},
                                                                 green);
    level.world().resource<renderer::DebugDrawList>().cross({0.0F, 0.0F, 0.0F}, 1.0F, green);

    const RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.debugUnderlay.size() == (renderer::kDebugDrawCompiled ? 2U : 0U));
    CHECK(extraction.packet.debugLines.size() == (renderer::kDebugDrawCompiled ? 6U : 0U)); // kept apart
    CHECK(level.world().resource<renderer::DebugUnderlay>().lines.vertices().empty());
    CHECK(extract(level).packet.debugUnderlay.empty()); // nothing drawn this frame
}

TEST_CASE("Render extraction: collider outlines are drawn while collision debug is on",
          "[scene][render][debug]") {
    Scene level("level");
    addCamera(level);
    const ecs::Entity box = level.spawn();
    level.add<Transform>(box);
    level.add<Collider>(box);
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().resource<renderer::DebugDrawList>().vertices().empty()); // off by default

    level.world().resource<CollisionDebug>().enabled = true;
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().resource<renderer::DebugDrawList>().lineCount() ==
          (renderer::kDebugDrawCompiled ? 12U : 0U));
}

TEST_CASE("Render extraction: cameras with a render target get its size", "[scene][render][targets]") {
    auto device = rhi::null::createHeadlessDevice({});
    auto renderer = *renderer::Renderer::create(*device);
    const renderer::RenderTargetHandle minimap = *renderer->createRenderTarget({.size = {64, 64}});
    Scene level("level");
    addCamera(level);
    const ecs::Entity mapCamera = addCamera(level, Vec3{0.0F}, -1);
    level.world().get<Camera>(mapCamera).target = minimap;

    SECTION("without the renderer, they are left out") {
        const RenderExtraction& extraction = extract(level);
        REQUIRE(extraction.packet.views.size() == 1);
        CHECK(extraction.packet.views[0].target.isNull());
    }
    SECTION("with it, their views have the target and its aspect ratio") {
        level.world().resource<RenderExtraction>().renderer = renderer.get();
        const RenderExtraction& extraction = extract(level);
        REQUIRE(extraction.packet.views.size() == 2);
        const auto map = std::ranges::find(extraction.packet.views, minimap, &renderer::RenderView::target);
        REQUIRE(map != extraction.packet.views.end());
        CHECK(map->camera.viewportSize == Vec2{64.0F, 64.0F});
        const auto main = std::ranges::find(extraction.packet.views, renderer::RenderTargetHandle{},
                                            &renderer::RenderView::target);
        REQUIRE(main != extraction.packet.views.end());
        CHECK(main->camera.viewportSize == Vec2{200.0F, 100.0F});

        // A destroyed target leaves its camera out.
        renderer->destroyRenderTarget(minimap);
        CHECK(extract(level).packet.views.size() == 1);
    }
    level.world().resource<RenderExtraction>().renderer = nullptr;
}

TEST_CASE("Render extraction: the player's color correction is a post effect unless the game simulates one",
          "[scene][render][accessibility]") {
    Scene level("colorblind");
    addCamera(level);
    CHECK_FALSE(extract(level).packet.post.colorVision.enabled);

    level.world().resource<AccessibilitySettings>().colorblind = kColorblindTritanopia;
    level.world().resource<AccessibilitySettings>().colorblindStrength = 0.5F;
    const renderer::ColorVision& corrected = extract(level).packet.post.colorVision;
    CHECK(corrected.enabled);
    CHECK(corrected.correct);
    CHECK(corrected.kind == renderer::ColorVisionKind::Tritanopia);
    CHECK(corrected.strength == 0.5F);
    CHECK(extract(level).packet.post.any());

    // The scene's PostProcess is a game's own, and not changed.
    CHECK_FALSE(level.world().resource<renderer::PostProcess>().colorVision.enabled);

    // A simulation of the game wins while it runs.
    level.world().resource<renderer::PostProcess>().colorVision = {
        .enabled = true, .kind = renderer::ColorVisionKind::Protanopia, .correct = false};
    const renderer::ColorVision& simulated = extract(level).packet.post.colorVision;
    CHECK(simulated.kind == renderer::ColorVisionKind::Protanopia);
    CHECK_FALSE(simulated.correct);

    // Off again, and out of range values are none.
    level.world().resource<renderer::PostProcess>().colorVision = {};
    level.world().resource<AccessibilitySettings>().colorblind = 7;
    CHECK_FALSE(extract(level).packet.post.colorVision.enabled);
    level.world().resource<AccessibilitySettings>().colorblind = kColorblindOff;
    CHECK_FALSE(extract(level).packet.post.colorVision.enabled);
}

TEST_CASE("Render extraction: the scene's fade becomes the last post effect, unless the game's covers more",
          "[scene][render][fade]") {
    Scene level("fade");
    addCamera(level);
    CHECK_FALSE(extract(level).packet.post.fade.active());

    level.world().resource<SceneFade>() = {.color = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
                                           .amount = 0.4F};
    const renderer::ScreenFade& fade = extract(level).packet.post.fade;
    CHECK(fade.active());
    CHECK(fade.amount == 0.4F);
    CHECK(fade.color.r == 1.0F);

    CHECK(fade.shape == renderer::ScreenFadeShape::Fade);
    SceneFade& cover = level.world().resource<SceneFade>();
    cover.uncover = true;
    cover.direction = {0.0F, -1.0F};
    cover.center = {0.1F, 0.2F};
    cover.softness = 0.7F;
    for (const auto& [shape, expected] :
         {std::pair{FadeShape::Wipe, renderer::ScreenFadeShape::Wipe},
          std::pair{FadeShape::Iris, renderer::ScreenFadeShape::Iris},
          std::pair{FadeShape::Dissolve, renderer::ScreenFadeShape::Dissolve},
          std::pair{FadeShape::Picture, renderer::ScreenFadeShape::Picture}}) {
        cover.shape = shape;
        cover.pictureSrgb = shape != FadeShape::Picture;
        const renderer::ScreenFade& shaped = extract(level).packet.post.fade;
        CHECK(shaped.shape == expected);
        CHECK(shaped.uncover);
        CHECK(shaped.direction == Vec2{0.0F, -1.0F});
        CHECK(shaped.center == Vec2{0.1F, 0.2F});
        CHECK(shaped.softness == 0.7F);
        CHECK(shaped.pictureSrgb == cover.pictureSrgb);
    }

    level.world().resource<renderer::PostProcess>().fade = {.amount = 0.9F};
    CHECK(extract(level).packet.post.fade.amount == 0.9F);
    level.world().resource<renderer::PostProcess>().fade = {.amount = 0.1F};
    CHECK(extract(level).packet.post.fade.amount == 0.4F);
}

TEST_CASE("Render extraction: a deformed sprite is a mesh of its grid, each corner moved by its offset",
          "[scene][render][deform]") {
    Scene scene("deform");
    addCamera(scene);
    // A 4 x 2 sprite centered on (1, 0), in 2 columns and 1 row.
    const ecs::Entity flag = addSprite(scene, {1.0F, 0.0F, 0.0F},
                                       {.uv = {.min = {0.0F, 0.5F}, .max = {0.5F, 1.0F}},
                                        .size = {4.0F, 2.0F},
                                        .tint = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
                                        .layer = 3});
    SpriteDeform& deform = scene.add<SpriteDeform>(flag, SpriteDeform{.columns = 2, .rows = 1});
    deform.offset(2, 0) = {0.5F, 1.0F}; // the top-right corner goes up and out
    CHECK(deform.offsets.size() == deform.cornerCount());
    CHECK(deform.cornerCount() == 6);

    const RenderExtraction& extraction = extract(scene);
    CHECK(extraction.packet.sprites.empty()); // drawn as a mesh, not a quad
    REQUIRE(extraction.packet.meshes.size() == 1);
    const renderer::MeshDrawItem& mesh = extraction.packet.meshes[0];
    CHECK(mesh.vertexCount == 6);
    CHECK(mesh.indexCount == 12);
    CHECK(mesh.layer == 3);
    CHECK(mesh.texture == testTexture().get().handle());
    const std::span<const renderer::SpriteVertex> vertices(extraction.packet.meshVertices);
    CHECK(vertices[0].position == Vec3{-1.0F, 1.0F, 0.0F}); // top left
    CHECK(vertices[1].position == Vec3{1.0F, 1.0F, 0.0F});  // top middle
    CHECK(vertices[2].position == Vec3{3.5F, 2.0F, 0.0F});  // top right, moved
    CHECK(vertices[5].position == Vec3{3.0F, -1.0F, 0.0F}); // bottom right
    CHECK(vertices[0].uv == Vec2{0.0F, 0.5F});
    CHECK(vertices[5].uv == Vec2{0.5F, 1.0F});
    CHECK(vertices[3].color == std::array<u8, 4>{255, 0, 0, 255});
    // The first cell as a sprite's quad: top left, bottom left, bottom right, top left, bottom right, top
    // right.
    const std::span<const u32> indices(extraction.packet.meshIndices);
    CHECK(std::vector<u32>(indices.begin(), indices.begin() + 6) == std::vector<u32>{0, 3, 4, 0, 4, 1});
    for (const u32 index : indices) {
        CHECK(index < mesh.vertexCount);
    }
}

TEST_CASE("Render extraction: a deformed sprite off every view is culled, and a grid of no cells has one",
          "[scene][render][deform]") {
    Scene scene("deform");
    addCamera(scene);
    const ecs::Entity away = addSprite(scene, {40.0F, 0.0F, 0.0F});
    scene.add<SpriteDeform>(away, SpriteDeform{.columns = 3, .rows = 3});
    // Its offset brings it into view: the moved corners count.
    const ecs::Entity reaching = addSprite(scene, {12.0F, 0.0F, 0.0F}, {.size = {1.0F, 1.0F}});
    SpriteDeform& reach = scene.add<SpriteDeform>(reaching, SpriteDeform{.columns = 1, .rows = 1});
    reach.offset(0, 1) = {-4.0F, 0.0F};
    const ecs::Entity flat = addSprite(scene, Vec3{0.0F});
    scene.add<SpriteDeform>(flat, SpriteDeform{.columns = 0, .rows = 0});

    const RenderExtraction& extraction = extract(scene);
    CHECK(extraction.culledSprites == 1);
    REQUIRE(extraction.packet.meshes.size() == 2);
    CHECK(extraction.packet.meshes[0].vertexCount + extraction.packet.meshes[1].vertexCount == 8);
    CHECK(extraction.packet.meshVertices.size() == 8); // nothing is left of the culled one
}

TEST_CASE("Render extraction: steady deformed sprites allocate nothing",
          "[scene][render][deform][allocation]") {
    Scene scene("deform");
    addCamera(scene);
    for (u32 i = 0; i < 100; ++i) {
        const ecs::Entity entity = addSprite(scene, {static_cast<f32>(i % 10) - 5.0F, 0.0F, 0.0F});
        scene.add<SpriteDeform>(entity, SpriteDeform{.columns = 4, .rows = 4}).offset(4, 4) = {0.1F, 0.1F};
    }
    RenderExtraction& extraction = extract(scene);
    extract(scene);
    REQUIRE(extraction.packet.meshes.size() == 100);
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        scene.run(ecs::Phase::Extract);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}
