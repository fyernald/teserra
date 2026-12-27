// Scene files of the components that need codecs (#662): the camera, sprites, tilemaps and texts, with the
// assets they refer to written by virtual path and loaded again through a registry.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/result.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/shapes.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

SceneWriteOptions countingIds(const assets::AssetRegistry* registry = nullptr) {
    return {.newId = [next = u64{1}]() mutable { return next++; }, .assets = registry};
}

// A scene with a texture and a tileset that the game made in code, the way examples do.
struct Registry {
    Registry()
        : device(rhi::null::createHeadlessDevice({})) {
        texture = assets.load<renderer::Texture>("game://hero", [&]() -> Result<renderer::Texture> {
            TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                               device->createTexture({.width = 32, .height = 16}));
            return renderer::Texture(*device, handle, {32, 16});
        });
        tileset = assets.load<Tileset>("game://tiles", [&]() -> Result<Tileset> {
            return Tileset::grid(texture, {.cellSize = {16, 16}, .count = 2}, {{}, {.solid = true}});
        });
    }

    std::unique_ptr<rhi::null::NullDevice> device;
    assets::AssetRegistry assets;
    assets::Asset<renderer::Texture> texture;
    assets::Asset<Tileset> tileset;
};

std::string write(ecs::World& world, const SceneWriteOptions& options = countingIds()) {
    const Result<std::string> text = writeScene(world, SceneSchema::builtIn(), options);
    REQUIRE(text.has_value());
    return text.value_or("");
}

SceneLoad read(ecs::World& world, std::string_view text, assets::AssetRegistry* assets = nullptr) {
    const Result<SceneLoad> loaded = readScene(world, SceneSchema::builtIn(), text, {.assets = assets});
    REQUIRE(loaded.has_value());
    return loaded.value_or(SceneLoad{});
}

ecs::Entity only(ecs::World& world) {
    ecs::Entity found;
    world.forEachEntity([&](ecs::Entity entity) { found = entity; });
    return found;
}

} // namespace

TEST_CASE("The built-in schema has the render components when there is a renderer",
          "[scene][scene_file][render]") {
    const SceneSchema schema = SceneSchema::builtIn();
    for (const char* name : {"Camera", "SpriteRenderer", "TilemapRenderer", "YSort", "Tilemap", "Text"}) {
        CHECK(schema.find(name) != nullptr);
    }
}

TEST_CASE("A camera round trips with its projection, and a default camera is empty",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity ortho = world.create();
    const ecs::Entity persp = world.create();
    const ecs::Entity plain = world.create();
    world.add<renderer::Camera>(
        ortho, renderer::Camera{.projection = renderer::Orthographic{.height = 18.0F, .nearPlane = -10.0F},
                                .viewport = {.position = {0.5F, 0.0F}, .size = {0.5F, 1.0F}},
                                .order = 3,
                                .clearColor = {.r = 0.1F, .g = 0.2F, .b = 0.3F, .a = 1.0F}});
    world.add<renderer::Camera>(persp, renderer::Camera{.projection = renderer::Perspective{
                                                            .fovYRadians = 0.9F, .farPlane = 500.0F}});
    world.add<renderer::Camera>(plain);

    const std::string saved = write(world);
    CHECK(saved.find("\"Camera\": {}") != std::string::npos);
    CHECK(saved.find("\"type\": \"Perspective\"") != std::string::npos);

    ecs::World loaded;
    const SceneLoad load = read(loaded, saved);
    CHECK(load.skippedMembers == 0);
    int seen = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        const renderer::Camera& camera = loaded.get<renderer::Camera>(entity);
        if (const auto* o = std::get_if<renderer::Orthographic>(&camera.projection);
            o != nullptr && camera.order == 3) {
            CHECK(o->height == 18.0F);
            CHECK(o->nearPlane == -10.0F);
            CHECK(o->farPlane == 100.0F); // the default
            CHECK(camera.viewport.position == Vec2{0.5F, 0.0F});
            CHECK(camera.viewport.size == Vec2{0.5F, 1.0F});
            CHECK(camera.clearColor.b == 0.3F);
            ++seen;
        } else if (const auto* p = std::get_if<renderer::Perspective>(&camera.projection)) {
            CHECK(p->fovYRadians == 0.9F);
            CHECK(p->farPlane == 500.0F);
            CHECK(p->nearPlane == 0.1F);
            ++seen;
        }
    });
    CHECK(seen == 2);
    CHECK(write(loaded) == write(loaded));
}

TEST_CASE("A sprite is written with its texture's path, and loaded again through the registry",
          "[scene][scene_file][render]") {
    Registry registry;
    ecs::World world;
    const ecs::Entity entity = world.create();
    world.add<Transform>(entity);
    SpriteRenderer sprite;
    sprite.texture = registry.texture;
    sprite.normalMap = registry.texture;
    sprite.uv = {.min = {0.0F, 0.5F}, .max = {0.5F, 1.0F}};
    sprite.size = {2.0F, 1.0F};
    sprite.tint = {.r = 1.0F, .g = 0.5F, .b = 0.25F, .a = 0.75F};
    sprite.blend = renderer::SpriteBlend::Additive;
    sprite.layer = -4;
    sprite.sortDepth = 1.5F;
    sprite.emissive = true;
    sprite.visible = false;
    world.add<SpriteRenderer>(entity, sprite);

    const std::string saved = write(world, countingIds(&registry.assets));
    CHECK(saved.find("\"texture\": \"game://hero\"") != std::string::npos);
    CHECK(saved.find("\"normalMap\": \"game://hero\"") != std::string::npos);
    CHECK(saved.find("\"blend\": \"Additive\"") != std::string::npos);

    ecs::World loaded;
    const SceneLoad load = read(loaded, saved, &registry.assets);
    CHECK(load.skippedMembers == 0);
    const SpriteRenderer& back = loaded.get<SpriteRenderer>(only(loaded));
    CHECK(back.texture == registry.texture); // the asset that the registry has under that path
    CHECK(back.normalMap == registry.texture);
    CHECK(back.uv == sprite.uv);
    CHECK(back.size == sprite.size);
    CHECK(back.tint.a == 0.75F);
    CHECK(back.blend == renderer::SpriteBlend::Additive);
    CHECK(back.layer == -4);
    CHECK(back.sortDepth == 1.5F);
    CHECK(back.emissive);
    CHECK_FALSE(back.visible);
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);
}

TEST_CASE("A scene read in the background holds assets that are loading, and draws them once they are ready",
          "[scene][scene_file][render][async]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets").has_value());
    constexpr std::array<u8, 4> kTexel{255, 0, 0, 255};
    files.addFile("/game/assets/hero.png", test::writePng(1, 1, test::PngColor::Rgba, kTexel));
    // Without a loading thread nothing is read before waitForLoads(), so the test sees both states.
    assets::AssetRegistry registry{{.mounts = &mounts, .loadingThread = false}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device).has_value());
    constexpr std::string_view kScene = R"({"version": 1, "entities": [
        {"id": "1", "components": {"Transform": {}, "Camera": {}}},
        {"id": "2", "components": {"Transform": {}, "SpriteRenderer": {"texture": "assets://hero.png"}}},
        {"id": "3", "components": {"Transform": {}, "SpriteRenderer": {"texture": "assets://none.png"}}}]})";

    Scene level("level");
    const Result<SceneLoad> load =
        readScene(level.world(), SceneSchema::builtIn(), kScene, {.assets = &registry, .background = true});
    REQUIRE(load.has_value());
    REQUIRE(load->entities.size() == 3);
    CHECK(load->skippedMembers == 0);
    const auto texture = [&](usize i) {
        return level.world().get<SpriteRenderer>(load->entities[i]).texture;
    };
    CHECK(texture(1).isLoading());
    CHECK(texture(2).isLoading());
    CHECK(registry.loadProgress().total == 2);
    CHECK(files.reads().empty());

    const auto drawn = [&] {
        RenderExtraction& extraction = level.world().resource<RenderExtraction>();
        extraction.targetSize = {200U, 100U};
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        return extraction.packet.sprites.size();
    };
    CHECK(drawn() == 0);
    registry.waitForLoads();
    CHECK(texture(1).isLoaded());
    CHECK(texture(2).isFallback());
    CHECK(drawn() == 2);

    // Read again without the option: the same assets, at once.
    ecs::World other;
    const SceneLoad same = read(other, kScene, &registry);
    CHECK(other.get<SpriteRenderer>(same.entities[1]).texture == texture(1));
}

TEST_CASE("A light occluder's outline round trips, open or closed", "[scene][scene_file][render][shadows]") {
    ecs::World world;
    const ecs::Entity wall = world.create();
    world.add<LightOccluder2D>(wall,
                               LightOccluder2D{.points = {{0.0F, 0.0F}, {3.0F, 0.5F}}, .closed = false});
    const ecs::Entity hidden = world.create();
    world.add<LightOccluder2D>(
        hidden, LightOccluder2D{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}}, .visible = false});

    const std::string saved = write(world);
    CHECK(saved.find("\"LightOccluder2D\"") != std::string::npos);
    ecs::World loaded;
    const SceneLoad load = read(loaded, saved);
    CHECK(load.skippedMembers == 0);
    usize seen = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        const LightOccluder2D& occluder = loaded.get<LightOccluder2D>(entity);
        if (occluder.points.size() == 2) {
            CHECK(occluder.points[1] == Vec2{3.0F, 0.5F});
            CHECK_FALSE(occluder.closed);
            CHECK(occluder.visible);
        } else {
            CHECK(occluder.points.size() == 3);
            CHECK(occluder.closed);
            CHECK_FALSE(occluder.visible);
        }
        ++seen;
    });
    CHECK(seen == 2);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A sprite's deformation round trips with its grid and offsets",
          "[scene][scene_file][render][deform]") {
    ecs::World world;
    const ecs::Entity flag = world.create();
    SpriteDeform deform{.columns = 3, .rows = 1};
    deform.offset(3, 0) = {0.25F, -0.5F};
    world.add<SpriteDeform>(flag, deform);

    const std::string saved = write(world);
    CHECK(saved.find("\"columns\": 3") != std::string::npos);
    ecs::World loaded;
    const SceneLoad load = read(loaded, saved);
    CHECK(load.skippedMembers == 0);
    const SpriteDeform& back = loaded.get<SpriteDeform>(only(loaded));
    CHECK(back.columns == 3);
    CHECK(back.rows == 1);
    REQUIRE(back.offsets.size() == 8);
    CHECK(back.offsets[3] == Vec2{0.25F, -0.5F});
    CHECK(back.offsets[0] == Vec2{0.0F});
    CHECK(write(loaded) == saved);
}

TEST_CASE("Lines, polygons and trails round trip; their triangles and points are made again",
          "[scene][scene_file][render]") {
    Registry registry;
    ecs::World world;
    const ecs::Entity laser = world.create();
    world.add<LineRenderer>(laser, LineRenderer{.points = {{0.0F, 0.0F}, {2.0F, 1.5F}, {4.0F, 0.0F}},
                                                .width = 0.25F,
                                                .endWidth = 0.5F,
                                                .endColor = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.5F},
                                                .closed = true,
                                                .join = LineJoin::Round,
                                                .cap = LineCap::Square,
                                                .texture = registry.texture,
                                                .textureMode = LineTexture::Tile,
                                                .dash = 0.5F,
                                                .gap = 0.25F,
                                                .dashOffset = 0.125F,
                                                .layer = 2});
    const ecs::Entity water = world.create();
    world.add<PolygonRenderer>(water,
                               PolygonRenderer{.points = {{0.0F, 0.0F}, {3.0F, 0.0F}, {0.0F, 2.0F}},
                                               .color = {.r = 0.0F, .g = 0.5F, .b = 1.0F, .a = 0.75F},
                                               .texture = registry.texture,
                                               .blend = renderer::SpriteBlend::Additive,
                                               .outlineWidth = 0.1F,
                                               .outlineColor = {.r = 1.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F},
                                               .outlineJoin = LineJoin::Round,
                                               .outlineTexture = registry.texture,
                                               .triangles = {0, 1, 2},
                                               .triangulated = {{0.0F, 0.0F}}});
    const ecs::Entity comet = world.create();
    world.add<TrailRenderer>(comet, TrailRenderer{.lifetime = 0.75F,
                                                  .maxPoints = 16,
                                                  .emitting = false,
                                                  .join = LineJoin::Bevel,
                                                  .texture = registry.texture,
                                                  .sortDepth = 1.0F,
                                                  .points = {{.position = {1.0F, 1.0F}, .age = 0.5F}}});

    const std::string saved = write(world, countingIds(&registry.assets));
    CHECK(saved.find("\"points\": [[0, 0], [2, 1.5], [4, 0]]") != std::string::npos);
    CHECK(saved.find("\"join\": \"Round\"") != std::string::npos);
    CHECK(saved.find("triangles") == std::string::npos);

    ecs::World loaded;
    const SceneLoad load = read(loaded, saved, &registry.assets);
    CHECK(load.skippedMembers == 0);
    REQUIRE(load.entities.size() == 3);
    const LineRenderer& line = loaded.get<LineRenderer>(load.entities[0]);
    CHECK(line.points == std::vector<Vec2>{{0.0F, 0.0F}, {2.0F, 1.5F}, {4.0F, 0.0F}});
    CHECK(line.endWidth == 0.5F);
    CHECK(line.endColor.a == 0.5F);
    CHECK(line.closed);
    CHECK(line.join == LineJoin::Round);
    CHECK(line.cap == LineCap::Square);
    CHECK(line.textureMode == LineTexture::Tile);
    CHECK(line.texture == registry.texture);
    CHECK(line.layer == 2);
    CHECK(line.dash == 0.5F);
    CHECK(line.gap == 0.25F);
    CHECK(line.dashOffset == 0.125F);
    const PolygonRenderer& polygon = loaded.get<PolygonRenderer>(load.entities[1]);
    CHECK(polygon.points.size() == 3);
    CHECK(polygon.color.b == 1.0F);
    CHECK(polygon.blend == renderer::SpriteBlend::Additive);
    CHECK(polygon.outlineWidth == 0.1F);
    CHECK(polygon.outlineColor.g == 1.0F);
    CHECK(polygon.outlineJoin == LineJoin::Round);
    CHECK(polygon.outlineTexture == registry.texture);
    CHECK(polygon.triangles.empty());
    CHECK(polygon.triangulated.empty());
    const TrailRenderer& trail = loaded.get<TrailRenderer>(load.entities[2]);
    CHECK(trail.lifetime == 0.75F);
    CHECK(trail.maxPoints == 16);
    CHECK_FALSE(trail.emitting);
    CHECK(trail.join == LineJoin::Bevel);
    CHECK(trail.sortDepth == 1.0F);
    CHECK(trail.points.empty());
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);
}

TEST_CASE("Assets without a registry are left out when writing and skipped when reading",
          "[scene][scene_file][render]") {
    const test::LogCapture logs;
    Registry registry;
    ecs::World world;
    SpriteRenderer sprite;
    sprite.texture = registry.texture;
    sprite.size = {3.0F, 3.0F};
    world.add<SpriteRenderer>(world.create(), sprite);

    const std::string without = write(world); // no registry: the path is not known
    CHECK(without.find("\"texture\"") == std::string::npos);
    CHECK(without.find("\"size\": [3, 3]") != std::string::npos);

    const std::string with = write(world, countingIds(&registry.assets));
    ecs::World loaded;
    const SceneLoad load = read(loaded, with, nullptr); // no registry to load from
    CHECK(load.skippedMembers == 1);
    const SpriteRenderer& back = loaded.get<SpriteRenderer>(only(loaded));
    CHECK(back.texture.isNull());
    CHECK(back.size == Vec2{3.0F, 3.0F});

    // A path that no loader and no file can make gives the registry's fallback or failure, not an error here.
    ecs::World missing;
    const SceneLoad broken = read(missing,
                                  R"({"version": 1, "entities": [{"id": "1", "components":
                                      {"SpriteRenderer": {"texture": "game://nothing-here.png"}}}]})",
                                  &registry.assets);
    CHECK(broken.skippedMembers == 0);
    CHECK_FALSE(missing.get<SpriteRenderer>(only(missing)).texture.isNull());
}

TEST_CASE("A tilemap renderer and its tileset round trip", "[scene][scene_file][render]") {
    Registry registry;
    ecs::World world;
    world.add<TilemapRenderer>(world.create(),
                               TilemapRenderer{.tileset = registry.tileset,
                                               .tint = {.r = 0.5F, .g = 0.5F, .b = 1.0F, .a = 1.0F},
                                               .layer = 2,
                                               .layerSpacing = 10,
                                               .ySortLayers = 0b10,
                                               .visible = false});
    const std::string saved = write(world, countingIds(&registry.assets));
    CHECK(saved.find("\"tileset\": \"game://tiles\"") != std::string::npos);
    ecs::World loaded;
    CHECK(read(loaded, saved, &registry.assets).skippedMembers == 0);
    const TilemapRenderer& back = loaded.get<TilemapRenderer>(only(loaded));
    CHECK(back.tileset == registry.tileset);
    CHECK(back.layerSpacing == 10);
    CHECK(back.layer == 2);
    CHECK(back.ySortLayers == 0b10);
    CHECK_FALSE(back.visible);
    CHECK(back.tint.b == 1.0F);
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);
}

TEST_CASE("A y-sort round trips with its offset, and a default one is empty", "[scene][scene_file][render]") {
    ecs::World world;
    world.add<YSort>(world.create(), YSort{.offset = -0.5F});
    world.add<YSort>(world.create());
    const std::string saved = write(world);
    CHECK(saved.find("\"YSort\": {}") != std::string::npos);
    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    std::vector<f32> offsets;
    loaded.forEachEntity([&](ecs::Entity entity) { offsets.push_back(loaded.get<YSort>(entity).offset); });
    CHECK(offsets == std::vector<f32>{-0.5F, 0.0F});
    CHECK(write(loaded) == saved);
}

TEST_CASE("Render layers and a camera's layer mask round trip, and the defaults are empty",
          "[scene][scene_file][render][layers]") {
    ecs::World world;
    const ecs::Entity ghost = world.create();
    world.add<RenderLayers>(ghost, RenderLayers{.mask = renderLayer(2) | renderLayer(5)});
    world.add<RenderLayers>(world.create());
    world.add<renderer::Camera>(world.create(), renderer::Camera{.layerMask = renderLayer(5)});
    const std::string saved = write(world);
    CHECK(saved.find("\"RenderLayers\": {}") != std::string::npos);
    CHECK(saved.find("\"layerMask\": 32") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    std::vector<u32> masks;
    u32 cameraMask = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const RenderLayers* layers = loaded.tryGet<RenderLayers>(entity)) {
            masks.push_back(layers->mask);
        }
        if (const renderer::Camera* camera = loaded.tryGet<renderer::Camera>(entity)) {
            cameraMask = camera->layerMask;
        }
    });
    CHECK(masks == std::vector<u32>{0b100100U, renderer::kDefaultRenderLayers});
    CHECK(cameraMask == 0b100000U);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A text round trips with its string, color and alignment", "[scene][scene_file][render]") {
    ecs::World world;
    Text text;
    text.text = "Line one\nLine \"two\" \xC3\xA9"; // an e with an acute accent
    text.size = 0.75F;
    text.color = {.r = 1.0F, .g = 0.0F, .b = 0.5F, .a = 1.0F};
    text.align = renderer::TextAlign::Center;
    text.wrapWidth = 12.0F;
    text.pivot = {0.5F, 0.5F};
    text.layer = 100;
    text.markup = true;
    world.add<Text>(world.create(), text);
    const std::string saved = write(world);
    CHECK(saved.find("\"align\": \"Center\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    const Text& back = loaded.get<Text>(only(loaded));
    CHECK(back.text == text.text);
    CHECK(back.size == 0.75F);
    CHECK(back.color.b == 0.5F);
    CHECK(back.align == renderer::TextAlign::Center);
    CHECK(back.wrapWidth == 12.0F);
    CHECK(back.pivot == Vec2{0.5F});
    CHECK(back.layer == 100);
    CHECK(back.markup);
    CHECK(write(loaded) == saved);
}

TEST_CASE("The images of a text round trip, and one without a name is skipped",
          "[scene][scene_file][render]") {
    Registry registry;
    ecs::World world;
    TextImages images;
    images.images.push_back({.name = "coin", .texture = registry.texture});
    images.images.push_back({.name = "key",
                             .texture = registry.texture,
                             .uv = {.min = {0.5F, 0.0F}, .max = {1.0F, 0.5F}},
                             .size = {2.0F, 1.5F},
                             .bottom = 0.25F});
    world.add<TextImages>(world.create(), images);
    const std::string saved = write(world, countingIds(&registry.assets));

    ecs::World loaded;
    CHECK(read(loaded, saved, &registry.assets).skippedMembers == 0);
    const TextImages& back = loaded.get<TextImages>(only(loaded));
    REQUIRE(back.images.size() == 2);
    CHECK(back.images[0].name == "coin");
    CHECK(back.images[0].texture.id() == registry.texture.id());
    CHECK(back.images[0].size == Vec2{1.0F});
    CHECK(back.images[1].name == "key");
    CHECK(back.images[1].uv == images.images[1].uv);
    CHECK(back.images[1].size == Vec2{2.0F, 1.5F});
    CHECK(back.images[1].bottom == 0.25F);
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);

    ecs::World bad;
    const std::string text =
        R"({"version": 1, "entities": [{"id": "1", "components": {"TextImages": {"images": [{"name": "a"}, {"size": [1, 1]}]}}}]})";
    CHECK(read(bad, text).skippedMembers == 1);
    CHECK(bad.get<TextImages>(only(bad)).images.size() == 1);
}

TEST_CASE("A tilemap round trips tile by tile, with negative coordinates and several layers",
          "[scene][scene_file][render]") {
    ecs::World world;
    Tilemap map;
    map.tileSize = {0.5F, 0.5F};
    TilemapLayer& ground = map.addLayer("ground");
    ground.setTile({0, 0}, 1);
    ground.setTile({31, 31}, 2);
    ground.setTile({32, 0}, 3);
    ground.setTile({-1, -1}, 4);
    ground.setTile({-33, 70}, 5);
    ground.setTile({5, 5}, 6);
    ground.setTile({5, 5}, kNoTile); // a chunk may end up with its tiles removed
    TilemapLayer& decor = map.addLayer("decor");
    decor.setTile({3, 4}, 7);
    world.add<Tilemap>(world.create(), std::move(map));

    const std::string saved = write(world);
    CHECK(saved.find("\"name\": \"decor\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    const Tilemap& back = loaded.get<Tilemap>(only(loaded));
    CHECK(back.tileSize == Vec2{0.5F});
    REQUIRE(back.layers.size() == 2);
    CHECK(back.layers[0].name() == "ground");
    CHECK(back.layers[1].name() == "decor");
    CHECK(back.layers[0].tile({0, 0}) == 1);
    CHECK(back.layers[0].tile({31, 31}) == 2);
    CHECK(back.layers[0].tile({32, 0}) == 3);
    CHECK(back.layers[0].tile({-1, -1}) == 4);
    CHECK(back.layers[0].tile({-33, 70}) == 5);
    CHECK(back.layers[0].tile({5, 5}) == kNoTile);
    CHECK(back.layers[1].tile({3, 4}) == 7);
    CHECK(back.layers[0].chunkCount() == 4); // the four chunks that have a tile
    CHECK(write(loaded) == saved);
}

TEST_CASE("A tilemap round trips its grid, art size and art offset", "[scene][scene_file][render]") {
    ecs::World world;
    Tilemap plain;
    plain.addLayer("ground").setTile({0, 0}, 1);
    world.add<Tilemap>(world.create(), std::move(plain));
    // An orthogonal map with art of its tile size writes none of them.
    const std::string orthogonal = write(world);
    for (const char* member : {"orientation", "stagger", "hexSideLength", "artSize", "artOffset"}) {
        CHECK(orthogonal.find(member) == std::string::npos);
    }

    ecs::World hexagonal;
    Tilemap map{.tileSize = {2.0F, 2.0F},
                .grid = {.orientation = TileOrientation::Hexagonal,
                         .staggerAxis = StaggerAxis::X,
                         .staggerIndex = StaggerIndex::Even,
                         .hexSideLength = 0.5F},
                .artSize = {2.0F, 3.0F},
                .artOffset = {0.0F, -0.25F}};
    map.addLayer("ground").setTile({1, 1}, 2);
    hexagonal.add<Tilemap>(hexagonal.create(), std::move(map));
    const std::string saved = write(hexagonal);
    CHECK(saved.find("\"orientation\": \"Hexagonal\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    const Tilemap& back = loaded.get<Tilemap>(only(loaded));
    CHECK(back.grid == TileGrid{.orientation = TileOrientation::Hexagonal,
                                .staggerAxis = StaggerAxis::X,
                                .staggerIndex = StaggerIndex::Even,
                                .hexSideLength = 0.5F});
    CHECK(back.artSize == Vec2{2.0F, 3.0F});
    CHECK(back.artOffset == Vec2{0.0F, -0.25F});
    CHECK(back.layers[0].tile({1, 1}) == 2);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A tilemap file with a bad chunk loads the good ones and counts the bad",
          "[scene][scene_file][render]") {
    const test::LogCapture logs;
    ecs::World world;
    // One chunk with 31 rows instead of 32, and a layer without a name.
    const SceneLoad load =
        read(world, R"({"version": 1, "entities": [{"id": "1", "components": {"Tilemap": {"layers": [
        {"name": "a", "chunks": [{"at": [0, 0], "rows": [[1]]}]},
        {"chunks": []}]}}}]})");
    CHECK(load.skippedMembers == 1);
    CHECK(world.get<Tilemap>(load.entities[0]).layers.size() == 1);
}

TEST_CASE("The components of sprites, particles and the interface are in the built-in schema",
          "[scene][scene_file][render]") {
    const SceneSchema schema = SceneSchema::builtIn();
    for (const char* name :
         {"SpriteAnimation", "TypedText",      "LocalizedText",    "ParticleEmitter", "LineRenderer",
          "PolygonRenderer", "TrailRenderer",  "UiRect",           "UiContainer",     "UiLayoutItem",
          "UiScroll",        "UiButton",       "UiSlider",         "UiProgressBar",   "UiNineSlice",
          "UiDropdown",      "UiDropdownList", "UiDropdownOption", "UiTooltip",       "UiScrollBar",
          "UiNumberField",   "UiSplitter",     "UiTextFit",        "UiModal",         "UiDraggable",
          "UiDropTarget",    "UiLinks",        "TextImages",       "UiMenu",          "UiMenuList",
          "UiMenuItem",      "UiContextMenu"}) {
        CHECK(schema.find(name) != nullptr);
    }
    // What a scene does not save, and why (docs/architecture/ecs.md#scene-files): derived or running state.
    for (const char* name : {"GlobalTransform", "Children", "UiResolved", "UiWidgetState", "UiFocus", "Tween",
                             "Timers", "UiClicked", "UiValueChanged", "UiDropdownChanged", "UiTooltipState",
                             "UiModalDismissed", "UiDragState", "UiDragStarted", "UiDropped",
                             "UiDragCancelled", "UiLinkClicked", "UiLinkState", "AnimationFinished"}) {
        CHECK(schema.find(name) == nullptr);
    }
}

TEST_CASE("A sprite animation round trips with its sheet, frames and mode, and not where it is",
          "[scene][scene_file][render]") {
    Registry registry;
    const assets::Asset<renderer::SpriteSheet> sheet =
        registry.assets.load<renderer::SpriteSheet>("game://strip.sheet", [&] {
            return renderer::SpriteSheet::grid(registry.texture,
                                               {.cellSize = {16, 16}, .namePrefix = "walk"});
        });
    ecs::World world;
    SpriteAnimation animation;
    animation.sheet = sheet;
    animation.frames = {0, 1, 1, 2};
    animation.fps = 12.0F;
    animation.mode = AnimationMode::PingPong;
    animation.speed = 0.5F;
    animation.setSize = false;
    animation.time = 3.0F; // where it is: not saved
    animation.frame = 2;
    world.add<SpriteAnimation>(world.create(), animation);
    const std::string saved = write(world, countingIds(&registry.assets));
    CHECK(saved.find("\"sheet\": \"game://strip.sheet\"") != std::string::npos);
    CHECK(saved.find("\"mode\": \"PingPong\"") != std::string::npos);
    CHECK(saved.find("\"time\"") == std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved, &registry.assets).skippedMembers == 0);
    const SpriteAnimation& back = loaded.get<SpriteAnimation>(only(loaded));
    CHECK(back.sheet.id() == sheet.id());
    CHECK(back.frames == std::vector<u32>{0, 1, 1, 2});
    CHECK(back.fps == 12.0F);
    CHECK(back.mode == AnimationMode::PingPong);
    CHECK(back.speed == 0.5F);
    CHECK_FALSE(back.setSize);
    CHECK(back.playing);
    CHECK(back.time == 0.0F);
    CHECK(back.frame == 0);
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);

    ecs::World bad;
    const std::string text =
        R"({"version": 1, "entities": [{"id": "1", "components": {"SpriteAnimation": {"frames": [0, -1], "mode": "Sideways", "fps": 5}}}]})";
    CHECK(read(bad, text).skippedMembers == 2); // the frames and the mode; the fps is read
    CHECK(bad.get<SpriteAnimation>(only(bad)).fps == 5.0F);
}

TEST_CASE("A particle attractor round trips its settings", "[scene][scene_file][render]") {
    ecs::World world;
    world.add<ParticleAttractor>(world.create(),
                                 ParticleAttractor{.strength = -4.0F, .radius = 3.0F, .absorbRadius = 0.5F});
    const std::string saved = write(world);
    CHECK(saved.find("\"ParticleAttractor\"") != std::string::npos);
    CHECK(saved.find("\"enabled\"") == std::string::npos); // a default

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    const ParticleAttractor& back = loaded.get<ParticleAttractor>(only(loaded));
    CHECK(back.strength == -4.0F);
    CHECK(back.radius == 3.0F);
    CHECK(back.absorbRadius == 0.5F);
    CHECK(back.enabled);
}

TEST_CASE("A particle emitter round trips its settings and starts again", "[scene][scene_file][render]") {
    Registry registry;
    ecs::World world;
    ParticleEmitter emitter;
    emitter.texture = registry.texture;
    emitter.rate = 40.0F;
    emitter.maxParticles = 1000;
    emitter.lifetime = 2.0F;
    emitter.direction = 1.5F;
    emitter.gravity = {0.0F, -9.0F};
    emitter.startColor = {.r = 1.0F, .g = 0.5F, .b = 0.0F, .a = 1.0F};
    emitter.blend = renderer::SpriteBlend::Alpha;
    emitter.layer = -3;
    emitter.localSpace = true;
    emitter.seed = 77;
    emitter.windInfluence = 0.25F;
    emitter.attractorInfluence = 0.5F;
    emitter.simulation = ParticleSimulation::Gpu;
    emitter.sizeOverLife = {{.time = 0.0F, .value = 0.1F, .ease = Ease::QuadOut},
                            {.time = 1.0F, .value = 0.0F}};
    emitter.colorOverLife = {{.time = 0.25F, .value = {.r = 1.0F, .g = 0.5F, .b = 0.0F, .a = 1.0F}}};
    emitter.particles.push_back({}); // running state: not saved
    emitter.pendingBurst = 9;
    world.add<ParticleEmitter>(world.create(), emitter);
    const std::string saved = write(world, countingIds(&registry.assets));
    CHECK(saved.find("\"texture\": \"game://hero\"") != std::string::npos);
    CHECK(saved.find("pendingBurst") == std::string::npos);
    CHECK(saved.find("\"emissive\"") == std::string::npos); // a default
    CHECK(saved.find("\"ease\": \"QuadOut\"") != std::string::npos);
    CHECK(saved.find("\"simulation\": \"Gpu\"") != std::string::npos);
    CHECK(saved.find("speedOverLife") == std::string::npos); // no keys

    ecs::World loaded;
    CHECK(read(loaded, saved, &registry.assets).skippedMembers == 0);
    const ParticleEmitter& back = loaded.get<ParticleEmitter>(only(loaded));
    CHECK(back.texture.id() == registry.texture.id());
    CHECK(back.rate == 40.0F);
    CHECK(back.maxParticles == 1000);
    CHECK(back.gravity == Vec2{0.0F, -9.0F});
    CHECK(back.startColor.g == 0.5F);
    CHECK(back.blend == renderer::SpriteBlend::Alpha);
    CHECK(back.layer == -3);
    CHECK(back.localSpace);
    CHECK(back.seed == 77);
    CHECK(back.windInfluence == 0.25F);
    CHECK(back.attractorInfluence == 0.5F);
    CHECK(back.simulation == ParticleSimulation::Gpu);
    REQUIRE(back.sizeOverLife.size() == 2);
    CHECK(back.sizeOverLife[0].value == 0.1F);
    CHECK(back.sizeOverLife[0].ease == Ease::QuadOut);
    CHECK(back.sizeOverLife[1].ease == Ease::Linear);
    REQUIRE(back.colorOverLife.size() == 1);
    CHECK(back.colorOverLife[0].time == 0.25F);
    CHECK(back.colorOverLife[0].value.g == 0.5F);
    CHECK(back.speedOverLife.empty());
    CHECK(back.particles.empty());
    CHECK(back.pendingBurst == 0);
    CHECK(write(loaded, countingIds(&registry.assets)) == saved);

    ecs::World bad;
    const std::string text =
        R"({"version": 1, "entities": [{"id": "1", "components": {"ParticleEmitter": {"sizeOverLife": [{"t": 0.5, "v": 1}, {"t": 0.2, "v": 2}], "colorOverLife": [{"t": 0, "v": [1, 1, 1, 1], "ease": "Wobbly"}], "speedOverLife": [{"t": 0, "v": 2}, {"t": 0, "v": 0}]}}}]})";
    CHECK(read(bad, text).skippedMembers == 2); // keys that go back, an unknown curve; a step is read
    const ParticleEmitter& partly = bad.get<ParticleEmitter>(only(bad));
    CHECK(partly.sizeOverLife.empty());
    CHECK(partly.colorOverLife.empty());
    CHECK(partly.speedOverLife.size() == 2);
}

TEST_CASE("Sub-emitters round trip by the ids of their emitters, and ones outside the file are left out",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity sparks = world.create();
    world.add<ParticleEmitter>(sparks, ParticleEmitter{.rate = 0.0F});
    const ecs::Entity rocket = world.create();
    const ecs::Entity outside = world.create(); // nothing saved: not in the file
    world.add<ParticleEmitter>(
        rocket, ParticleEmitter{
                    .subEmitters = {{.emitter = sparks, .trigger = SubEmitterTrigger::Death, .count = 40},
                                    {.emitter = outside, .trigger = SubEmitterTrigger::Birth},
                                    {.emitter = rocket, .trigger = SubEmitterTrigger::Birth, .count = 2}}});
    const std::string saved = write(world);
    CHECK(saved.find("\"subEmitters\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity backRocket;
    ecs::Entity backSparks;
    loaded.forEachEntity([&](ecs::Entity entity) {
        (loaded.get<ParticleEmitter>(entity).subEmitters.empty() ? backSparks : backRocket) = entity;
    });
    const std::vector<SubEmitter>& subs = loaded.get<ParticleEmitter>(backRocket).subEmitters;
    REQUIRE(subs.size() == 2);
    CHECK(subs[0].emitter == backSparks);
    CHECK(subs[0].trigger == SubEmitterTrigger::Death);
    CHECK(subs[0].count == 40);
    CHECK(subs[1].emitter == backRocket);
    CHECK(subs[1].trigger == SubEmitterTrigger::Birth);
    CHECK(subs[1].count == 2);
    CHECK(write(loaded) == saved);

    // An unknown id or trigger skips the list and leaves the emitter's own as it was.
    ecs::World bad;
    const SceneLoad load =
        read(bad, R"({"version": 1, "entities": [{"id": "1", "components": {"ParticleEmitter":
        {"subEmitters": [{"emitter": "9", "trigger": "Death", "count": 1}]}}},
        {"id": "2", "components": {"ParticleEmitter": {"subEmitters": [{"emitter": "1", "trigger": "Hit", "count": 1}]}}}]})");
    CHECK(load.skippedMembers == 2);
}

TEST_CASE("Particle collision round trips with its tilemap by id, and without it when the map is not saved",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity map = world.create();
    world.add<Tilemap>(map, Tilemap{.tileSize = {1.0F, 1.0F}, .layers = {}});
    const ecs::Entity rain = world.create();
    world.add<ParticleEmitter>(rain, ParticleEmitter{.collision = {.tilemap = map,
                                                                   .layer = "roofs",
                                                                   .colliders = 0b110U,
                                                                   .bounce = 0.1F,
                                                                   .friction = 0.6F,
                                                                   .lifeLost = 1.0F}});
    const ecs::Entity plain = world.create();
    world.add<ParticleEmitter>(plain, ParticleEmitter{.rate = 3.0F});
    const std::string saved = write(world);
    CHECK(saved.find("\"collision\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity backMap;
    ecs::Entity backRain;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<Tilemap>(entity)) {
            backMap = entity;
        } else if (loaded.get<ParticleEmitter>(entity).collision.colliders != 0) {
            backRain = entity;
        }
    });
    const ParticleCollision& collision = loaded.get<ParticleEmitter>(backRain).collision;
    CHECK(collision.tilemap == backMap);
    CHECK(collision.layer == "roofs");
    CHECK(collision.colliders == 0b110U);
    CHECK(collision.bounce == 0.1F);
    CHECK(collision.friction == 0.6F);
    CHECK(collision.lifeLost == 1.0F);
    CHECK(write(loaded) == saved);

    // A map outside the file is left out, keeping the colliders; an emitter that collides with nothing
    // writes no collision.
    ecs::World partial;
    const ecs::Entity outside = partial.create(); // nothing saved: not in the file
    const ecs::Entity spray = partial.create();
    partial.add<ParticleEmitter>(
        spray, ParticleEmitter{.collision = {.tilemap = outside, .layer = "x", .colliders = 1U}});
    const std::string kept = write(partial);
    CHECK(kept.find("\"tilemap\"") == std::string::npos);
    CHECK(kept.find("\"colliders\"") != std::string::npos);

    // An unknown map, a map without a layer or a bounce that is not a number skips the collision.
    ecs::World bad;
    const SceneLoad load = read(bad, R"({"version": 1, "entities": [
        {"id": "1", "components": {"ParticleEmitter": {"collision": {"tilemap": "9", "layer": "a"}}}},
        {"id": "2", "components": {"ParticleEmitter": {"collision": {"tilemap": "1"}}}},
        {"id": "3", "components": {"ParticleEmitter": {"collision": {"colliders": 1, "bounce": "high"}}}}]})");
    CHECK(load.skippedMembers == 3);
}

TEST_CASE("The interface components round trip, and what they do while running is not saved",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity bar = world.create();
    world.add<UiRect>(bar, UiRect::anchored({0.0F, 1.0F}, {16.0F, -16.0F}, {200.0F, 24.0F}));
    world.get<UiRect>(bar).layer = 5;
    world.get<UiRect>(bar).clipChildren = true;
    world.add<UiProgressBar>(bar, UiProgressBar{.value = 0.4F,
                                                .direction = UiFillDirection::BottomToTop,
                                                .trailDelay = 1.0F,
                                                .trail = 0.9F,
                                                .hold = 0.3F});
    const ecs::Entity button = world.create();
    world.add<UiButton>(button, UiButton{.disabled = true, .state = UiButtonState::Pressed});
    world.add<UiSlider>(button, UiSlider{.value = 0.75F, .step = 0.25F});
    world.add<UiNineSlice>(button, UiNineSlice{.border = {4.0F, 4.0F, 8.0F, 8.0F}, .unitsPerTexel = 0.5F});
    const std::string saved = write(world);
    CHECK(saved.find("\"direction\": \"BottomToTop\"") != std::string::npos);
    CHECK(saved.find("\"state\"") == std::string::npos);
    CHECK(saved.find("\"hold\"") == std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity barBack;
    ecs::Entity buttonBack;
    loaded.forEachEntity(
        [&](ecs::Entity entity) { (loaded.has<UiProgressBar>(entity) ? barBack : buttonBack) = entity; });
    CHECK(loaded.get<UiRect>(barBack).anchorMin == Vec2{0.0F, 1.0F});
    CHECK(loaded.get<UiRect>(barBack).size == Vec2{200.0F, 24.0F});
    CHECK(loaded.get<UiRect>(barBack).layer == 5);
    CHECK(loaded.get<UiRect>(barBack).clipChildren);
    CHECK(loaded.get<UiProgressBar>(barBack).direction == UiFillDirection::BottomToTop);
    CHECK(loaded.get<UiProgressBar>(barBack).value == 0.4F);
    CHECK(loaded.get<UiProgressBar>(barBack).hold == 0.0F);
    CHECK(loaded.get<UiButton>(buttonBack).disabled);
    CHECK(loaded.get<UiButton>(buttonBack).state == UiButtonState::Normal);
    CHECK(loaded.get<UiSlider>(buttonBack).value == 0.75F);
    CHECK(loaded.get<UiNineSlice>(buttonBack).border == Vec4{4.0F, 4.0F, 8.0F, 8.0F});
    CHECK(write(loaded) == saved);
}

TEST_CASE("A dropdown round trips with its list and options pointing at it, saved closed",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity field = world.create();
    world.add<UiDropdown>(field, UiDropdown{.selected = 2, .open = true});
    const ecs::Entity list = world.create();
    world.add<UiDropdownList>(list, UiDropdownList{.dropdown = field});
    const ecs::Entity option = world.create();
    world.add<UiDropdownOption>(option, UiDropdownOption{.dropdown = field, .index = 2});
    const std::string saved = write(world);
    CHECK(saved.find("\"open\"") == std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity fieldBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiDropdown>(entity)) {
            fieldBack = entity;
        }
    });
    REQUIRE_FALSE(fieldBack.isNull());
    CHECK(loaded.get<UiDropdown>(fieldBack).selected == 2);
    CHECK_FALSE(loaded.get<UiDropdown>(fieldBack).open);
    usize references = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const UiDropdownList* back = loaded.tryGet<UiDropdownList>(entity)) {
            CHECK(back->dropdown == fieldBack);
            ++references;
        }
        if (const UiDropdownOption* back = loaded.tryGet<UiDropdownOption>(entity)) {
            CHECK(back->dropdown == fieldBack);
            CHECK(back->index == 2);
            ++references;
        }
    });
    CHECK(references == 2);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A tooltip round trips pointing at its tip", "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity tip = world.create();
    world.add<UiRect>(tip, UiRect{.size = Vec2{120.0F, 24.0F}});
    const ecs::Entity button = world.create();
    world.add<UiTooltip>(button, UiTooltip{.tip = tip, .delay = 0.25F, .gap = 8.0F});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity tipBack;
    ecs::Entity buttonBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiRect>(entity)) {
            tipBack = entity;
        }
        if (loaded.has<UiTooltip>(entity)) {
            buttonBack = entity;
        }
    });
    REQUIRE_FALSE(tipBack.isNull());
    REQUIRE_FALSE(buttonBack.isNull());
    const UiTooltip& back = loaded.get<UiTooltip>(buttonBack);
    CHECK(back.tip == tipBack);
    CHECK(back.delay == 0.25F);
    CHECK(back.gap == 8.0F);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A modal round trips with its first focus and how it closes, not its open state",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity button = world.create();
    world.add<UiButton>(button);
    const ecs::Entity panel = world.create();
    world.add<UiModal>(panel, UiModal{.firstFocus = button,
                                      .closeOnCancel = false,
                                      .closeOnOutsidePress = true,
                                      .shown = true,
                                      .returnFocus = button});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity buttonBack;
    ecs::Entity panelBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiButton>(entity)) {
            buttonBack = entity;
        }
        if (loaded.has<UiModal>(entity)) {
            panelBack = entity;
        }
    });
    REQUIRE_FALSE(buttonBack.isNull());
    REQUIRE_FALSE(panelBack.isNull());
    const UiModal& back = loaded.get<UiModal>(panelBack);
    CHECK(back.firstFocus == buttonBack);
    CHECK_FALSE(back.closeOnCancel);
    CHECK(back.closeOnOutsidePress);
    CHECK_FALSE(back.shown); // what the modal system writes starts over
    CHECK(back.returnFocus.isNull());
    CHECK(write(loaded) == saved);
}

TEST_CASE("A draggable round trips with its kinds, threshold and ghost, and a drop target with what it takes",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity ghost = world.create();
    world.add<UiRect>(ghost);
    const ecs::Entity item = world.create();
    world.add<UiDraggable>(item, UiDraggable{.kinds = 6U, .threshold = 10.0F, .ghost = ghost});
    const ecs::Entity slot = world.create();
    world.add<UiDropTarget>(slot, UiDropTarget{.accepts = 2U});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity ghostBack;
    ecs::Entity itemBack;
    ecs::Entity slotBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiRect>(entity)) {
            ghostBack = entity;
        }
        if (loaded.has<UiDraggable>(entity)) {
            itemBack = entity;
        }
        if (loaded.has<UiDropTarget>(entity)) {
            slotBack = entity;
        }
    });
    REQUIRE_FALSE(ghostBack.isNull());
    REQUIRE_FALSE(itemBack.isNull());
    REQUIRE_FALSE(slotBack.isNull());
    const UiDraggable& back = loaded.get<UiDraggable>(itemBack);
    CHECK(back.kinds == 6U);
    CHECK(back.threshold == 10.0F);
    CHECK(back.ghost == ghostBack);
    CHECK(loaded.get<UiDropTarget>(slotBack).accepts == 2U);
    CHECK(write(loaded) == saved);
}

namespace {

bool updateRenderGoldens() {
#ifdef _MSC_VER
    char* value = nullptr;
    usize size = 0;
    const bool set = _dupenv_s(&value, &size, "TESERRA_UPDATE_GOLDENS") == 0 && value != nullptr;
    std::free(value); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return set;
#else
    return std::getenv("TESERRA_UPDATE_GOLDENS") != nullptr; // NOLINT(concurrency-mt-unsafe)
#endif
}

} // namespace

TEST_CASE("The format of the render components is the golden file", "[scene][scene_file][render][golden]") {
    Registry registry;
    ecs::World world;
    const ecs::Entity sprite = world.create();
    SpriteRenderer hero;
    hero.texture = registry.texture;
    hero.uv = {.min = {0.0F, 0.5F}, .max = {0.5F, 1.0F}};
    hero.size = {2.0F, 1.0F};
    hero.blend = renderer::SpriteBlend::Additive;
    hero.layer = -4;
    world.add<SpriteRenderer>(sprite, hero);
    world.add<renderer::Camera>(world.create(),
                                renderer::Camera{.projection = renderer::Perspective{.fovYRadians = 0.9F},
                                                 .order = 3,
                                                 .clearColor = {.r = 0.1F, .g = 0.2F, .b = 0.3F, .a = 1.0F}});
    world.add<renderer::Camera>(world.create(),
                                renderer::Camera{.projection = renderer::Orthographic{.height = 18.0F}});
    Text text;
    text.text = "Golden \"text\"";
    text.align = renderer::TextAlign::Center;
    world.add<Text>(world.create(), text);
    Tilemap map;
    map.tileSize = {0.5F, 0.5F};
    TilemapLayer& ground = map.addLayer("ground");
    ground.setTile({0, 0}, 1);
    ground.setTile({-1, 33}, 2);
    world.add<Tilemap>(world.create(), std::move(map));
    world.add<TilemapRenderer>(world.create(),
                               TilemapRenderer{.tileset = registry.tileset, .layerSpacing = 10});

    const std::string saved = write(world, countingIds(&registry.assets));
    const std::filesystem::path path =
        std::filesystem::path(TESERRA_SCENE_GOLDEN_DIR) / "scene_v1_render.tscene";
    if (updateRenderGoldens()) {
        std::ofstream(path, std::ios::binary) << saved;
        return;
    }
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::string golden((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::erase(golden, '\r');
    CHECK(saved == golden);

    ecs::World loaded;
    CHECK(read(loaded, golden, &registry.assets).skippedMembers == 0);
    CHECK(write(loaded, countingIds(&registry.assets)) == golden);

    // A file that was saved while the codecs held the plain members too: another order, the same scene.
    std::ifstream older(std::filesystem::path(TESERRA_SCENE_GOLDEN_DIR) / "scene_v1_render_older.tscene",
                        std::ios::binary);
    REQUIRE(older.good());
    const std::string olderText((std::istreambuf_iterator<char>(older)), std::istreambuf_iterator<char>());
    ecs::World same;
    CHECK(read(same, olderText, &registry.assets).skippedMembers == 0);
    CHECK(write(same, countingIds(&registry.assets)) == golden);
}

TEST_CASE("A container, its scroll and its items round trip, with the kind and the alignments by name",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity grid = world.create();
    world.add<UiRect>(grid, UiRect::filled(4.0F));
    world.add<UiContainer>(grid, UiContainer{.kind = UiLayoutKind::Grid,
                                             .spacing = 6.0F,
                                             .padding = {1.0F, 2.0F, 3.0F, 4.0F},
                                             .main = UiAlign::Center,
                                             .cross = UiAlign::End,
                                             .columns = 3,
                                             .fitHeight = true});
    world.add<UiScroll>(grid, UiScroll{.offset = {0.0F, 24.0F}, .horizontal = true, .wheelStep = 32.0F});
    const ecs::Entity cell = world.create();
    world.add<UiRect>(cell);
    world.add<UiLayoutItem>(cell,
                            UiLayoutItem{.grow = 2.5F, .minSize = {10.0F, 20.0F}, .maxSize = {300.0F, 0.0F}});
    const std::string saved = write(world);
    CHECK(saved.find("\"kind\": \"Grid\"") != std::string::npos);
    CHECK(saved.find("\"cross\": \"End\"") != std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    bool sawGrid = false;
    bool sawItem = false;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const UiContainer* container = loaded.tryGet<UiContainer>(entity)) {
            sawGrid = true;
            CHECK(container->kind == UiLayoutKind::Grid);
            CHECK(container->spacing == 6.0F);
            CHECK(container->padding == Vec4{1.0F, 2.0F, 3.0F, 4.0F});
            CHECK(container->main == UiAlign::Center);
            CHECK(container->cross == UiAlign::End);
            CHECK(container->columns == 3);
            CHECK_FALSE(container->fitWidth);
            CHECK(container->fitHeight);
            const UiScroll* scroll = loaded.tryGet<UiScroll>(entity);
            REQUIRE(scroll != nullptr);
            CHECK(scroll->offset == Vec2{0.0F, 24.0F});
            CHECK(scroll->horizontal);
            CHECK(scroll->vertical);
            CHECK(scroll->wheelStep == 32.0F);
        }
        if (const UiLayoutItem* item = loaded.tryGet<UiLayoutItem>(entity)) {
            sawItem = true;
            CHECK(item->grow == 2.5F);
            CHECK(item->minSize == Vec2{10.0F, 20.0F});
            CHECK(item->maxSize == Vec2{300.0F, 0.0F});
        }
    });
    CHECK(sawGrid);
    CHECK(sawItem);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A typed text round trips with its pace, not the text it is typing",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity box = world.create();
    TypedText typed{.charsPerSecond = 12.0F, .punctuationPause = 0.5F, .unscaled = false};
    typed.show("Hello there.");
    world.add<TypedText>(box, std::move(typed));
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity back;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<TypedText>(entity)) {
            back = entity;
        }
    });
    REQUIRE_FALSE(back.isNull());
    const TypedText& again = loaded.get<TypedText>(back);
    CHECK(again.charsPerSecond == 12.0F);
    CHECK(again.punctuationPause == 0.5F);
    CHECK_FALSE(again.unscaled);
    CHECK(again.text().empty()); // the text is the game's to show
    CHECK(write(loaded) == saved);
}

TEST_CASE("A localized text round trips with its key, count and arguments, and is shown again",
          "[scene][scene_file][render][localization]") {
    ecs::World world;
    const ecs::Entity title = world.create();
    world.add<LocalizedText>(title, LocalizedText{.key = "menu.play"});
    const ecs::Entity items = world.create();
    LocalizedText counted{.key = "hud.items", .count = 3};
    counted.setArgument("name", "Ada");
    counted.setArgument("level", 2);
    counted.setArgument("hard", true);
    counted.shown = true; // what the system did is not saved
    counted.revision = 7;
    world.add<LocalizedText>(items, std::move(counted));
    const std::string saved = write(world);
    CHECK(saved.find("shown") == std::string::npos);
    CHECK(saved.find("revision") == std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    std::vector<const LocalizedText*> texts;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const LocalizedText* text = loaded.tryGet<LocalizedText>(entity)) {
            texts.push_back(text);
        }
    });
    REQUIRE(texts.size() == 2);
    const LocalizedText* plain = texts[0]->key == "menu.play" ? texts[0] : texts[1];
    const LocalizedText* again = texts[0] == plain ? texts[1] : texts[0];
    CHECK(plain->key == "menu.play");
    CHECK_FALSE(plain->count.has_value());
    CHECK(plain->arguments.size() == 0);
    CHECK(again->key == "hud.items");
    CHECK(again->count == 3);
    CHECK(again->arguments.getOr<std::string>("name", "") == "Ada");
    CHECK(again->arguments.getOr<i32>("level", 0) == 2);
    CHECK(again->arguments.getOr<bool>("hard", false));
    CHECK_FALSE(again->shown); // the system shows it again
    CHECK(again->revision == 0);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A localized text with a wrong member keeps the others",
          "[scene][scene_file][render][localization]") {
    ecs::World world;
    const SceneLoad load = read(world, R"({"version": 1, "entities": [{"id": "1", "components": {
        "LocalizedText": {"key": "menu.quit", "count": "many", "arguments": {"name": "Ada", "list": [1]}}}}]})");
    CHECK(load.skippedMembers == 2);
    const LocalizedText& text = world.get<LocalizedText>(load.entities[0]);
    CHECK(text.key == "menu.quit");
    CHECK_FALSE(text.count.has_value());
    CHECK(text.arguments.getOr<std::string>("name", "") == "Ada");
    CHECK_FALSE(text.arguments.has("list"));
}

TEST_CASE("A scroll bar round trips pointing at its scroll and thumb, not its drag",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity list = world.create();
    world.add<UiRect>(list, UiRect{.size = Vec2{100.0F, 100.0F}});
    world.add<UiScroll>(list);
    const ecs::Entity thumb = world.create();
    world.add<UiRect>(thumb, UiRect{.size = Vec2{8.0F, 8.0F}});
    const ecs::Entity track = world.create();
    world.add<UiRect>(track, UiRect{.size = Vec2{8.0F, 100.0F}});
    world.add<UiScrollBar>(track, UiScrollBar{.scroll = list,
                                              .thumb = thumb,
                                              .vertical = false,
                                              .minThumb = 24.0F,
                                              .hideWhenFits = true,
                                              .dragging = true,
                                              .grab = 5.0F});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity trackBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiScrollBar>(entity)) {
            trackBack = entity;
        }
    });
    REQUIRE_FALSE(trackBack.isNull());
    const UiScrollBar& back = loaded.get<UiScrollBar>(trackBack);
    CHECK(loaded.has<UiScroll>(back.scroll));
    CHECK(loaded.has<UiRect>(back.thumb));
    CHECK_FALSE(back.vertical);
    CHECK(back.minThumb == 24.0F);
    CHECK(back.hideWhenFits);
    CHECK_FALSE(back.dragging);
    CHECK(write(loaded) == saved);
}

TEST_CASE("Scene files: a number field keeps a 32-bit whole number exactly", "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity field = world.create();
    world.add<UiRect>(field);
    world.add<UiNumberField>(field, UiNumberField{.value = 4294967295.0, .step = 1.0});
    const std::string saved = write(world);
    CHECK(saved.find("4294967295") != std::string::npos); // a whole number, not 4.29497e+09

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    bool found = false;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const UiNumberField* number = loaded.tryGet<UiNumberField>(entity)) {
            found = true;
            CHECK(number->value == 4294967295.0);
        }
    });
    CHECK(found);
}

TEST_CASE("Scene files: a number field keeps its value and limits, not its drag or typing",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity field = world.create();
    world.add<UiRect>(field);
    world.add<UiNumberField>(field, UiNumberField{.value = 2.5F,
                                                  .step = 0.5F,
                                                  .min = -1.0F,
                                                  .max = 8.0F,
                                                  .dragSpeed = 0.25F,
                                                  .threshold = 5.0F,
                                                  .decimals = 1,
                                                  .pressed = true,
                                                  .dragging = true,
                                                  .editing = true});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity back;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiNumberField>(entity)) {
            back = entity;
        }
    });
    REQUIRE_FALSE(back.isNull());
    const UiNumberField& number = loaded.get<UiNumberField>(back);
    CHECK(number.value == 2.5F);
    CHECK(number.step == 0.5F);
    CHECK(number.min == -1.0F);
    CHECK(number.max == 8.0F);
    CHECK(number.dragSpeed == 0.25F);
    CHECK(number.threshold == 5.0F);
    CHECK(number.decimals == 1);
    CHECK_FALSE(number.pressed);
    CHECK_FALSE(number.dragging);
    CHECK_FALSE(number.editing);
    CHECK(write(loaded) == saved);

    // A field left at its limits, the largest numbers there are, reads back the same.
    ecs::World plain;
    plain.add<UiNumberField>(plain.create());
    ecs::World plainBack;
    CHECK(read(plainBack, write(plain)).skippedMembers == 0);
    plainBack.forEachEntity([&](ecs::Entity entity) {
        CHECK(plainBack.get<UiNumberField>(entity).max == std::numeric_limits<f64>::max());
    });
}

TEST_CASE("Scene files: a splitter keeps its panes and its fraction, not its drag",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity left = world.create();
    world.add<UiRect>(left);
    const ecs::Entity right = world.create();
    world.add<UiRect>(right);
    const ecs::Entity bar = world.create();
    world.add<UiRect>(bar, UiRect{.size = Vec2{8.0F, 0.0F}});
    world.add<UiSplitter>(bar, UiSplitter{.first = left,
                                          .second = right,
                                          .fraction = 0.3F,
                                          .minFirst = 40.0F,
                                          .minSecond = 60.0F,
                                          .dragging = true,
                                          .grab = 3.0F});
    const std::string saved = write(world);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity barBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiSplitter>(entity)) {
            barBack = entity;
        }
    });
    REQUIRE_FALSE(barBack.isNull());
    const UiSplitter& back = loaded.get<UiSplitter>(barBack);
    CHECK(loaded.has<UiRect>(back.first));
    CHECK(loaded.has<UiRect>(back.second));
    CHECK(back.fraction == 0.3F);
    CHECK(back.minFirst == 40.0F);
    CHECK(back.minSecond == 60.0F);
    CHECK_FALSE(back.dragging);
    CHECK(write(loaded) == saved);
}

TEST_CASE("A menu round trips with its bar, list, items and context menu pointing at it, saved closed",
          "[scene][scene_file][render]") {
    ecs::World world;
    const ecs::Entity bar = world.create();
    world.add<UiRect>(bar);
    const ecs::Entity title = world.create();
    world.add<UiMenu>(title, UiMenu{.bar = bar, .open = true, .source = bar});
    const ecs::Entity list = world.create();
    world.add<UiMenuList>(list, UiMenuList{.menu = title});
    const ecs::Entity item = world.create();
    world.add<UiMenuItem>(item, UiMenuItem{.menu = title, .command = 7});
    const ecs::Entity row = world.create();
    world.add<UiContextMenu>(row, UiContextMenu{.menu = title});
    const std::string saved = write(world);
    CHECK(saved.find("\"open\"") == std::string::npos);
    CHECK(saved.find("\"source\"") == std::string::npos);

    ecs::World loaded;
    CHECK(read(loaded, saved).skippedMembers == 0);
    ecs::Entity titleBack;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (loaded.has<UiMenu>(entity)) {
            titleBack = entity;
        }
    });
    REQUIRE_FALSE(titleBack.isNull());
    CHECK_FALSE(loaded.get<UiMenu>(titleBack).open);
    CHECK(loaded.isAlive(loaded.get<UiMenu>(titleBack).bar));
    usize references = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const UiMenuList* back = loaded.tryGet<UiMenuList>(entity)) {
            CHECK(back->menu == titleBack);
            ++references;
        }
        if (const UiMenuItem* back = loaded.tryGet<UiMenuItem>(entity)) {
            CHECK(back->menu == titleBack);
            CHECK(back->command == 7);
            ++references;
        }
        if (const UiContextMenu* back = loaded.tryGet<UiContextMenu>(entity)) {
            CHECK(back->menu == titleBack);
            ++references;
        }
    });
    CHECK(references == 3);
    CHECK(write(loaded) == saved);
}

TEST_CASE(
    "codecMemberJson and setCodecMember: a member of a codec as the file has it, read in as a file does",
    "[scene][scene_file]") {
    Registry registry;
    const SceneSchema schema = SceneSchema::builtIn();
    const SceneSchema::Entry* entry = schema.find("SpriteRenderer");
    REQUIRE(entry != nullptr);
    SpriteRenderer sprite{.texture = registry.texture};
    CHECK(codecMemberJson(*entry, &sprite, "texture", &registry.assets) ==
          std::optional<std::string>("\"game://hero\""));
    SpriteRenderer plain;
    CHECK_FALSE(codecMemberJson(*entry, &plain, "texture", &registry.assets).has_value()); // nothing written

    REQUIRE(setCodecMember(*entry, &plain, "texture", "\"game://hero\"", &registry.assets).has_value());
    CHECK(plain.texture.id() == registry.texture.id());
    CHECK_FALSE(setCodecMember(*entry, &plain, "texture", "\"game://hero", &registry.assets).has_value());
    CHECK_FALSE(setCodecMember(*entry, &plain, "nothing", "1", &registry.assets).has_value());
    const SceneSchema::Entry* name = schema.find("Name");
    REQUIRE(name != nullptr);
    CHECK_FALSE(codecMemberJson(*name, &plain, "value", nullptr).has_value()); // no codec
}
