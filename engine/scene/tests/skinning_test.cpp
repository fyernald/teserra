// Skinning (ADR-0038, part of #589): a posed Skeleton's parts drawn as meshes of the sprite pass, their
// vertices moved by their joints into world space every frame, culled by the views, and textured from the
// model's images.

#include <teserra/scene/skinning.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kEpsilon = 1e-5F;
constexpr Vec3 kZ{0.0F, 0.0F, 1.0F};

void checkNear(const Vec3& actual, const Vec3& expected) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, kEpsilon));
    CHECK_THAT(actual.y, WithinAbs(expected.y, kEpsilon));
    CHECK_THAT(actual.z, WithinAbs(expected.z, kEpsilon));
}

// A vertex at `position` moved by `first` and `second` by `weights`.
assets::GltfVertex vertex(Vec2 position, u16 first, u16 second = 0, Vec2 weights = {1.0F, 0.0F}) {
    return {.position = Vec3{position, 0.0F},
            .uv = position,
            .joints = {first, second, 0, 0},
            .weights = Vec4{weights, 0.0F, 0.0F}};
}

// A quad of four vertices, as two counter-clockwise triangles.
std::vector<u32> quad() {
    return {0, 1, 2, 0, 2, 3};
}

// A body at the origin and an arm 2 to its right. The torso, a 2x2 square around the body, follows the body
// and has no image. The arm, from x = 2 to 3 and y = 0 to 0.5, has its inner edge on the body, its outer
// bottom corner half on the body and half on the arm, and its outer top corner on the arm.
assets::GltfModel puppet() {
    assets::GltfModel model;
    assets::GltfJoint body;
    body.name = "body";
    assets::GltfJoint arm;
    arm.name = "arm";
    arm.parent = 0;
    arm.translation = {2.0F, 0.0F, 0.0F};
    arm.inverseBind = math::compose({-2.0F, 0.0F, 0.0F}, Quat{1.0F, 0.0F, 0.0F, 0.0F}, Vec3{1.0F});
    model.joints = {body, arm};

    assets::GltfPart torso;
    torso.name = "torso";
    torso.vertices = {vertex({-1.0F, -1.0F}, 0), vertex({1.0F, -1.0F}, 0), vertex({1.0F, 1.0F}, 0),
                      vertex({-1.0F, 1.0F}, 0)};
    torso.indices = quad();
    torso.color = {.r = 0.5F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    assets::GltfPart limb;
    limb.name = "arm";
    limb.vertices = {vertex({2.0F, 0.0F}, 0), vertex({3.0F, 0.0F}, 0, 1, {0.5F, 0.5F}),
                     vertex({3.0F, 0.5F}, 1), vertex({2.0F, 0.5F}, 0)};
    limb.indices = quad();
    limb.image = 0;
    model.parts = {torso, limb};
    model.images = {assets::GltfImage{.path = "assets://characters/arm.png"}};
    return model;
}

// The models and textures of a test, on a null device, with files mounted at assets://.
struct Fixture {
    Fixture() {
        const std::vector<u8> texels(usize{4} * 2 * 4, 255);
        files.addFile("/game/assets/characters/arm.png", test::writePng(4, 2, test::PngColor::Rgba, texels));
        REQUIRE(mounts.mount("assets", "/game/assets"));
        REQUIRE(renderer::registerAssetLoaders(registry, *device));
    }

    assets::Asset<assets::GltfModel> load(const std::string& path, assets::GltfModel model) {
        return registry.load<assets::GltfModel>(path,
                                                [&] { return Result<assets::GltfModel>(std::move(model)); });
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
};

// A camera at the origin showing 10 world units vertically: with a 200 x 100 target, x in [-10, 10] and y in
// [-5, 5].
void addCamera(Scene& scene) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera);
    scene.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
}

// A frame's PostUpdate (GlobalTransforms, the skeletons' joints) and Extract.
RenderExtraction& extract(Scene& scene) {
    RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = {200U, 100U};
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract);
    return extraction;
}

Vec3 position(const RenderExtraction& extraction, usize index) {
    return extraction.packet.meshVertices.at(index).position;
}

} // namespace

TEST_CASE("Skinning: part textures come from the model's files and stored images, white without one",
          "[scene][skinning]") {
    Fixture fixture;
    assets::GltfModel model = puppet();
    const std::vector<u8> texels(usize{3} * 3 * 4, 128);
    const std::vector<std::byte> png = test::writePng(3, 3, test::PngColor::Rgba, texels);
    model.images.push_back({.bytes = png, .mimeType = "image/png"});
    model.images.push_back({.bytes = {std::byte{1}, std::byte{2}}, .mimeType = "image/png"});
    model.parts.push_back(model.parts[1]); // 2: a second part of the file's image
    model.parts.push_back(model.parts[1]);
    model.parts[3].image = 1; // 3: the stored PNG
    model.parts.push_back(model.parts[1]);
    model.parts[4].image = 2;              // 4: stored bytes that are not an image
    model.parts.push_back(model.parts[0]); // 5: a second part without an image

    const std::vector<assets::Asset<renderer::Texture>> textures =
        gltfPartTextures(model, "assets://characters/hero.glb", fixture.registry, *fixture.device);
    REQUIRE(textures.size() == model.parts.size());
    REQUIRE(textures[0].isLoaded());
    CHECK(textures[0].get().size() == UVec2{1U});
    CHECK(textures[5] == textures[0]);
    REQUIRE(textures[1].isLoaded());
    CHECK(textures[1].get().size() == UVec2{4U, 2U});
    CHECK(textures[2] == textures[1]);
    REQUIRE(textures[3].isLoaded());
    CHECK(textures[3].get().size() == UVec2{3U});
    CHECK(textures[3] == fixture.registry.load<renderer::Texture>("assets://characters/hero.glb#image1"));
    // Bytes that are not a PNG, and a file that is missing, give the texture's fallback, as for any texture.
    CHECK(textures[4].isFallback());

    model.images[0].path = "assets://characters/missing.png";
    const std::vector<assets::Asset<renderer::Texture>> missing =
        gltfPartTextures(model, "assets://characters/hero.glb", fixture.registry, *fixture.device);
    CHECK(missing[1].isFallback());
}

TEST_CASE("Skinning: parts are moved by their joints into world space and drawn as meshes in file order",
          "[scene][skinning]") {
    Fixture fixture;
    const assets::Asset<assets::GltfModel> model = fixture.load("game://puppet", puppet());
    const std::vector<assets::Asset<renderer::Texture>> textures =
        gltfPartTextures(model.get(), "game://puppet", fixture.registry, *fixture.device);
    Scene scene{"skinning"};
    addCamera(scene);
    const ecs::Entity hero = scene.spawn();
    scene.add<Transform>(hero, Transform{.position = {1.0F, 0.0F, 0.0F}});
    scene.add<Skeleton>(hero, Skeleton{.model = model});
    scene.add<SkinnedMeshRenderer>(hero,
                                   SkinnedMeshRenderer{.textures = textures,
                                                       .tint = {.r = 1.0F, .g = 0.5F, .b = 1.0F, .a = 1.0F},
                                                       .blend = renderer::SpriteBlend::Additive,
                                                       .layer = 3,
                                                       .sortDepth = -2.0F});

    const RenderExtraction& rest = extract(scene);
    const renderer::FramePacket& packet = rest.packet;
    REQUIRE(packet.meshes.size() == 2);
    REQUIRE(packet.meshVertices.size() == 8);
    CHECK(packet.meshIndices == std::vector<u32>{0, 1, 2, 0, 2, 3, 0, 1, 2, 0, 2, 3});
    for (usize index = 0; index < 2; ++index) {
        const renderer::MeshDrawItem& mesh = packet.meshes[index];
        CHECK(mesh.firstVertex == index * 4);
        CHECK(mesh.vertexCount == 4);
        CHECK(mesh.firstIndex == index * 6);
        CHECK(mesh.indexCount == 6);
        CHECK(mesh.texture == textures[index].get().handle());
        CHECK(mesh.blend == renderer::SpriteBlend::Additive);
        CHECK(mesh.layer == 3);
        CHECK(mesh.sortDepth == -2.0F);
    }
    // The rest pose is the bind pose, moved by the entity.
    checkNear(position(rest, 0), {0.0F, -1.0F, 0.0F});
    checkNear(position(rest, 2), {2.0F, 1.0F, 0.0F});
    checkNear(position(rest, 5), {4.0F, 0.0F, 0.0F});
    checkNear(position(rest, 6), {4.0F, 0.5F, 0.0F});
    // The part's color times the tint; the texture coordinates as the model has them.
    CHECK(packet.meshVertices[0].color == std::array<u8, 4>{128, 128, 255, 255});
    CHECK(packet.meshVertices[4].color == std::array<u8, 4>{255, 128, 255, 255});
    CHECK(packet.meshVertices[5].uv == Vec2{3.0F, 0.0F});
    CHECK(packet.meshVertices[0].flash[3] == 0);

    // The arm turned a quarter: its top corner swings round its joint, and the corner shared by the body and
    // the arm lands halfway between where each would put it.
    Skeleton& skeleton = scene.world().get<Skeleton>(hero);
    skeleton.pose[1].rotation = math::angleAxis(math::radians(90.0F), kZ);
    const RenderExtraction& turned = extract(scene);
    checkNear(position(turned, 4), {3.0F, 0.0F, 0.0F});
    checkNear(position(turned, 5), {3.5F, 0.5F, 0.0F});
    checkNear(position(turned, 6), {2.5F, 1.0F, 0.0F});
    checkNear(position(turned, 1), {2.0F, -1.0F, 0.0F});

    // The entity's scale and rotation move every part.
    Transform& transform = scene.world().get<Transform>(hero);
    transform.position = Vec3{0.0F};
    transform.scale = Vec3{2.0F};
    transform.setRotation2D(math::radians(90.0F));
    skeleton.resetPose();
    const RenderExtraction& moved = extract(scene);
    checkNear(position(moved, 2), {-2.0F, 2.0F, 0.0F});
    checkNear(position(moved, 5), {0.0F, 6.0F, 0.0F});
}

TEST_CASE("Skinning: hidden, unposed, untextured and unseen models draw nothing", "[scene][skinning]") {
    Fixture fixture;
    const assets::Asset<assets::GltfModel> model = fixture.load("game://puppet", puppet());
    const std::vector<assets::Asset<renderer::Texture>> textures =
        gltfPartTextures(model.get(), "game://puppet", fixture.registry, *fixture.device);
    Scene scene{"skinning"};
    addCamera(scene);
    const ecs::Entity hero = scene.spawn();
    scene.add<Transform>(hero);
    scene.add<Skeleton>(hero, Skeleton{.model = model});
    scene.add<SkinnedMeshRenderer>(hero, SkinnedMeshRenderer{.textures = textures, .visible = false});
    // A skeleton without a ready model has no joints to skin with.
    const ecs::Entity unposed = scene.spawn();
    scene.add<Transform>(unposed);
    scene.add<Skeleton>(unposed);
    scene.add<SkinnedMeshRenderer>(unposed, SkinnedMeshRenderer{.textures = textures});
    CHECK(extract(scene).packet.meshes.empty());

    // Only the parts with a ready texture draw: here the arm.
    SkinnedMeshRenderer& mesh = scene.world().get<SkinnedMeshRenderer>(hero);
    mesh.visible = true;
    mesh.textures[0] = {};
    const RenderExtraction& armOnly = extract(scene);
    REQUIRE(armOnly.packet.meshes.size() == 1);
    CHECK(armOnly.packet.meshes[0].firstVertex == 0);
    CHECK(armOnly.packet.meshVertices.size() == 4);
    mesh.textures.clear();
    CHECK(extract(scene).packet.meshes.empty());

    // A model outside every view is taken back out of the packet and counted.
    mesh.textures = textures;
    scene.world().get<Transform>(hero).position = {100.0F, 0.0F, 0.0F};
    const RenderExtraction& unseen = extract(scene);
    CHECK(unseen.packet.meshes.empty());
    CHECK(unseen.packet.meshVertices.empty());
    CHECK(unseen.packet.meshIndices.empty());
    CHECK(unseen.culledMeshes == 1);
    // Partly in view is seen.
    scene.world().get<Transform>(hero).position = {7.5F, 0.0F, 0.0F};
    const RenderExtraction& edge = extract(scene);
    CHECK(edge.packet.meshes.size() == 2);
    CHECK(edge.culledMeshes == 0);
}

TEST_CASE("Skinning: the flash at the player's share, and a steady frame allocates nothing",
          "[scene][skinning]") {
    Fixture fixture;
    const assets::Asset<assets::GltfModel> model = fixture.load("game://puppet", puppet());
    const std::vector<assets::Asset<renderer::Texture>> textures =
        gltfPartTextures(model.get(), "game://puppet", fixture.registry, *fixture.device);
    Scene scene{"skinning"};
    addCamera(scene);
    constexpr usize kModels = 32;
    for (usize index = 0; index < kModels; ++index) {
        const ecs::Entity entity = scene.spawn();
        scene.add<Transform>(entity, Transform{.position = {static_cast<f32>(index % 8) - 4.0F, 0.0F, 0.0F}});
        scene.add<Skeleton>(entity, Skeleton{.model = model});
        scene.add<SkinnedMeshRenderer>(
            entity,
            SkinnedMeshRenderer{.textures = textures, .flash = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.8F}});
    }
    scene.world().resource<AccessibilitySettings>() = {.flash = 0.5F};
    const RenderExtraction& first = extract(scene);
    REQUIRE(first.packet.meshes.size() == kModels * 2);
    CHECK(first.packet.meshVertices[0].flash == std::array<u8, 4>{255, 0, 0, 102});

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        static_cast<void>(extract(scene));
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.world().resource<RenderExtraction>().packet.meshVertices.size() == kModels * 8);
}
