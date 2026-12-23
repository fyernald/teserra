// Lines, polygons and trails (part of #591): the stroke's geometry (widths, joins, caps, closed loops, the
// texture's U and V), and the three components drawn as meshes of the sprite pass, moved by their entity,
// culled by the views and steady without allocations.

#include <teserra/scene/shapes.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;
using renderer::SpriteVertex;

namespace {

// A stroke appended to an empty mesh.
struct Mesh {
    std::vector<SpriteVertex> vertices;
    std::vector<u32> indices;

    Mesh(std::vector<StrokePoint> points, const StrokeStyle& style) {
        appendStroke(points, style, 0.0F, 0, vertices, indices);
    }

    [[nodiscard]] Vec2 at(usize index) const { return Vec2{vertices.at(index).position}; }

    // The area the triangles cover, counting any overlap twice.
    [[nodiscard]] f32 area() const {
        f32 sum = 0.0F;
        for (usize i = 0; i + 2 < indices.size(); i += 3) {
            const Vec2 a = at(indices[i]);
            const Vec2 b = at(indices[i + 1]);
            const Vec2 c = at(indices[i + 2]);
            sum += std::abs(((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x))) * 0.5F;
        }
        return sum;
    }

    // The farthest the vertices from `first` up to `last` are from `point`.
    [[nodiscard]] f32 reach(Vec2 point, usize first = 0,
                            usize last = std::numeric_limits<usize>::max()) const {
        f32 farthest = 0.0F;
        for (usize i = first; i < std::min(last, vertices.size()); ++i) {
            farthest = std::max(farthest, math::length(at(i) - point));
        }
        return farthest;
    }
};

StrokePoint point(Vec2 position, f32 width = 1.0F, f32 u = 0.0F) {
    return {.position = position, .width = width, .u = u};
}

// The textures of a test, on a null device.
struct Fixture {
    Fixture() { REQUIRE(renderer::registerAssetLoaders(registry, *device)); }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    assets::Asset<renderer::Texture> white = renderer::whiteTexture(registry, *device);
};

// A camera at the origin showing 10 world units vertically: with a 200 x 100 target, x in [-10, 10] and y in
// [-5, 5].
void addCamera(Scene& scene) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera);
    scene.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
}

// A frame of `seconds`: PostUpdate (GlobalTransforms, the trails and the polygons' triangles) and Extract.
RenderExtraction& frame(Scene& scene, f32 seconds = 0.0F) {
    scene.world().resource<Time>().advance(seconds, 1.0F / 60.0F);
    RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = {200U, 100U};
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract);
    return extraction;
}

} // namespace

TEST_CASE("appendStroke: a straight line is one quad of its width, U along and V across", "[scene][shapes]") {
    const Mesh mesh({point({0.0F, 0.0F}, 1.0F, 0.0F), point({4.0F, 0.0F}, 2.0F, 1.0F)}, {});

    REQUIRE(mesh.vertices.size() == 4);
    CHECK(mesh.indices.size() == 6);
    CHECK(mesh.area() == Approx(6.0F));    // a trapezoid from 1 to 2 wide over 4
    CHECK(mesh.at(0) == Vec2{0.0F, 0.5F}); // the left side of a line going right is up
    CHECK(mesh.at(1) == Vec2{0.0F, -0.5F});
    CHECK(mesh.at(2) == Vec2{4.0F, 1.0F});
    CHECK(mesh.vertices[0].uv == Vec2{0.0F, 0.0F});
    CHECK(mesh.vertices[1].uv == Vec2{0.0F, 1.0F});
    CHECK(mesh.vertices[3].uv == Vec2{1.0F, 1.0F});
    CHECK(mesh.vertices[0].color == std::array<u8, 4>{255, 255, 255, 255});
    CHECK(mesh.vertices[0].flash == std::array<u8, 4>{});
}

TEST_CASE("appendStroke: square caps reach half the width further, round ones a half circle",
          "[scene][shapes]") {
    const std::vector<StrokePoint> line{point({0.0F, 0.0F}), point({2.0F, 0.0F})};
    const Mesh square(line, {.cap = LineCap::Square});
    CHECK(square.area() == Approx(3.0F));
    CHECK(square.at(0) == Vec2{-0.5F, 0.5F});

    const Mesh round(line, {.cap = LineCap::Round});
    CHECK(round.area() == Approx(2.0F + (0.25F * std::numbers::pi_v<f32>)).epsilon(0.02));
    CHECK(round.reach({1.0F, 0.0F}) == Approx(1.5F));
    for (const SpriteVertex& vertex : round.vertices) {
        CHECK(vertex.uv.y >= 0.0F);
        CHECK(vertex.uv.y <= 1.0F);
    }
}

TEST_CASE("appendStroke: a miter corner shares two vertices and covers the bend once", "[scene][shapes]") {
    // Right, then up: an L of two segments of 2, 1 wide.
    const std::vector<StrokePoint> bend{point({0.0F, 0.0F}), point({2.0F, 0.0F}), point({2.0F, 2.0F})};
    const Mesh miter(bend, {.join = LineJoin::Miter});

    CHECK(miter.vertices.size() == 6);
    CHECK(miter.indices.size() == 12);
    CHECK(math::length(miter.at(2) - Vec2{1.5F, 0.5F}) < 1e-5F);  // the inner corner
    CHECK(math::length(miter.at(3) - Vec2{2.5F, -0.5F}) < 1e-5F); // the outer corner
    CHECK(miter.area() == Approx(4.0F));
}

TEST_CASE("appendStroke: bevel and round corners fill the outer side, and a sharp miter is cut",
          "[scene][shapes]") {
    const std::vector<StrokePoint> bend{point({0.0F, 0.0F}), point({2.0F, 0.0F}), point({2.0F, 2.0F})};
    const Mesh bevel(bend, {.join = LineJoin::Bevel});
    CHECK(bevel.vertices.size() == 7);
    CHECK(bevel.area() == Approx(4.0F - 0.125F)); // the miter's corner square less half of it
    CHECK(bevel.reach({2.0F, 0.0F}, 2, 5) == Approx(std::sqrt(0.5F))); // the corner's three

    const Mesh round(bend, {.join = LineJoin::Round});
    CHECK(round.vertices.size() > 7);
    CHECK(round.reach({2.0F, 0.0F}, 2, round.vertices.size() - 2) == Approx(std::sqrt(0.5F)));
    CHECK(round.area() > bevel.area());
    CHECK(round.area() < 4.0F);

    // A turn of almost all the way back reaches past the miter limit, so it is cut like a bevel.
    const std::vector<StrokePoint> spike{point({0.0F, 0.0F}), point({4.0F, 0.0F}), point({0.0F, 0.2F})};
    const Mesh cut(spike, {.join = LineJoin::Miter, .miterLimit = 4.0F});
    CHECK(cut.vertices.size() == 7);
    CHECK(cut.reach({4.0F, 0.0F}, 2, 5) <= 2.0F + 1e-4F); // the inner side stops at the miter limit
}

TEST_CASE("appendStroke: a closed stroke joins its ends, on the first point or on one of its own",
          "[scene][shapes]") {
    const std::vector<StrokePoint> square{point({0.0F, 0.0F}, 1.0F, 0.0F), point({4.0F, 0.0F}, 1.0F, 0.25F),
                                          point({4.0F, 4.0F}, 1.0F, 0.5F), point({0.0F, 4.0F}, 1.0F, 0.75F)};
    const Mesh loop(square, {.closed = true});
    CHECK(loop.vertices.size() == 8);
    CHECK(loop.indices.size() == 24);
    CHECK(loop.area() == Approx((5.0F * 5.0F) - (3.0F * 3.0F)));

    std::vector<StrokePoint> closing = square;
    closing.push_back(point({0.0F, 0.0F}, 1.0F, 1.0F));
    const Mesh ended(closing, {.closed = true});
    CHECK(ended.vertices.size() == 10);
    CHECK(ended.area() == Approx(loop.area()));
    CHECK(ended.vertices[8].uv.x == 1.0F); // the loop ends at U 1 on its own vertices
    CHECK(ended.at(8) == ended.at(0));
}

TEST_CASE("appendStroke: repeated points are skipped, and too few points append nothing", "[scene][shapes]") {
    const Mesh repeated({point({0.0F, 0.0F}), point({0.0F, 0.0F}), point({2.0F, 0.0F}), point({2.0F, 0.0F})},
                        {});
    CHECK(repeated.vertices.size() == 4);
    CHECK(repeated.area() == Approx(2.0F));

    CHECK(Mesh({point({1.0F, 1.0F}), point({1.0F, 1.0F})}, {}).vertices.empty());
    CHECK(Mesh({point({0.0F, 0.0F}), point({1.0F, 0.0F})}, {.closed = true}).vertices.empty());

    std::vector<SpriteVertex> vertices(3);
    std::vector<u32> indices;
    const std::vector<StrokePoint> line{point({0.0F, 0.0F}), point({1.0F, 0.0F})};
    appendStroke(line, {}, 2.0F, 3, vertices, indices);
    CHECK(vertices.size() == 7);
    CHECK(vertices[3].position.z == 2.0F);
    CHECK(*std::ranges::max_element(indices) == 3); // counted from the mesh's first vertex
}

TEST_CASE("appendDashedStroke: dashes of a pattern, each a stroke of its own with the stroke's U",
          "[scene][shapes][dashes]") {
    const std::vector<StrokePoint> line{point({0.0F, 0.0F}, 1.0F, 0.0F), point({10.0F, 0.0F}, 1.0F, 1.0F)};
    std::vector<StrokePoint> scratch;
    const auto dashed = [&](DashPattern pattern, std::span<const StrokePoint> points) {
        Mesh mesh({}, {});
        appendDashedStroke(points, {}, pattern, 0.0F, 0, mesh.vertices, mesh.indices, scratch);
        return mesh;
    };

    // 2 on, 1 off over 10: dashes at 0, 3, 6 and 9, the last cut at the end.
    const Mesh plain = dashed({.dash = 2.0F, .gap = 1.0F}, line);
    CHECK(plain.vertices.size() == 16);
    CHECK(plain.indices.size() == 24);
    CHECK(plain.area() == Approx(7.0F));
    CHECK(plain.at(4).x == Approx(3.0F));
    CHECK(plain.vertices[4].uv.x == Approx(0.3F)); // the line's U where the dash starts

    // An offset moves the pattern along: dashes at 1, 4 and 7. A negative one, or one past the pattern,
    // gives the same as the offset it equals.
    const Mesh moved = dashed({.dash = 2.0F, .gap = 1.0F, .offset = 1.0F}, line);
    CHECK(moved.vertices.size() == 12);
    CHECK(moved.at(0).x == Approx(1.0F));
    CHECK(dashed({.dash = 2.0F, .gap = 1.0F, .offset = -2.0F}, line).vertices.size() == 12);
    CHECK(dashed({.dash = 2.0F, .gap = 1.0F, .offset = 7.0F}, line).at(0).x == Approx(1.0F));

    // A dash goes round a corner with the stroke's join: 3 of an L of 2 and 2, a mitered quarter turn.
    const std::vector<StrokePoint> corner{point({0.0F, 0.0F}), point({2.0F, 0.0F}), point({2.0F, 2.0F})};
    const Mesh bent = dashed({.dash = 3.0F, .gap = 2.0F}, corner);
    CHECK(bent.area() == Approx(3.0F));
    CHECK(bent.reach({2.0F, 1.0F}) < 2.6F);

    // No gap, no dash, or too many dashes: the stroke whole.
    CHECK(dashed({.dash = 2.0F}, line).vertices.size() == 4);
    CHECK(dashed({.gap = 2.0F}, line).vertices.size() == 4);
    CHECK(dashed({.dash = 0.001F, .gap = 0.001F}, line).vertices.size() == 4);
}

TEST_CASE("LineRenderer: a mesh of the sprite pass in the entity's space, with its width and colors along",
          "[scene][shapes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    const ecs::Entity laser = scene.spawn();
    scene.add<Transform>(laser, Transform{.position = {1.0F, 2.0F, 0.0F}, .scale = {2.0F, 2.0F, 1.0F}});
    scene.add<LineRenderer>(laser, LineRenderer{.points = {{0.0F, 0.0F}, {2.0F, 0.0F}},
                                                .width = 0.5F,
                                                .endWidth = 0.5F,
                                                .color = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
                                                .endColor = {.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F},
                                                .texture = fixture.white,
                                                .blend = renderer::SpriteBlend::Additive,
                                                .layer = 3,
                                                .sortDepth = 0.5F});

    const RenderExtraction& extraction = frame(scene);

    REQUIRE(extraction.packet.meshes.size() == 1);
    const renderer::MeshDrawItem& mesh = extraction.packet.meshes[0];
    CHECK(mesh.vertexCount == 4);
    CHECK(mesh.indexCount == 6);
    CHECK(mesh.texture == fixture.white.get().handle());
    CHECK(mesh.blend == renderer::SpriteBlend::Additive);
    CHECK(mesh.layer == 3);
    CHECK(mesh.sortDepth == 0.5F);
    const std::vector<SpriteVertex>& vertices = extraction.packet.meshVertices;
    CHECK(vertices[0].position == Vec3{1.0F, 2.5F, 0.0F}); // scaled by 2 and moved
    CHECK(vertices[3].position == Vec3{5.0F, 1.5F, 0.0F});
    CHECK(vertices[0].color == std::array<u8, 4>{255, 0, 0, 255});
    CHECK(vertices[3].color == std::array<u8, 4>{0, 0, 255, 255});
}

TEST_CASE("LineRenderer: tiled U, hidden lines, lines without a texture and lines out of view",
          "[scene][shapes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    const ecs::Entity rope = scene.spawn();
    scene.add<Transform>(rope);
    scene.add<LineRenderer>(rope, LineRenderer{.points = {{0.0F, 0.0F}, {3.0F, 0.0F}},
                                               .width = 0.5F,
                                               .texture = fixture.white,
                                               .textureMode = LineTexture::Tile});
    const ecs::Entity far = scene.spawn();
    scene.add<Transform>(far, Transform{.position = {50.0F, 0.0F, 0.0F}});
    scene.add<LineRenderer>(far,
                            LineRenderer{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}}, .texture = fixture.white});
    const ecs::Entity bare = scene.spawn();
    scene.add<Transform>(bare);
    scene.add<LineRenderer>(bare, LineRenderer{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}}});

    const RenderExtraction& extraction = frame(scene);

    REQUIRE(extraction.packet.meshes.size() == 1);
    CHECK(extraction.packet.meshVertices[3].uv.x == Approx(6.0F)); // 3 long, repeated every 0.5
    CHECK(extraction.culledMeshes == 1);
    CHECK(extraction.packet.meshVertices.size() == 4);

    scene.world().get<LineRenderer>(rope).visible = false;
    CHECK(frame(scene).packet.meshes.empty());
}

TEST_CASE("PolygonRenderer: the outline's triangles, made again when it changes, the texture over its box",
          "[scene][shapes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    const ecs::Entity pool = scene.spawn();
    scene.add<Transform>(pool, Transform{.position = {0.0F, 1.0F, 0.0F}});
    // An L, clockwise.
    scene.add<PolygonRenderer>(
        pool,
        PolygonRenderer{
            .points = {{0.0F, 0.0F}, {0.0F, 3.0F}, {1.0F, 3.0F}, {1.0F, 1.0F}, {3.0F, 1.0F}, {3.0F, 0.0F}},
            .color = {.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 0.5F},
            .texture = fixture.white});

    const RenderExtraction& extraction = frame(scene);

    REQUIRE(extraction.packet.meshes.size() == 1);
    CHECK(extraction.packet.meshes[0].vertexCount == 6);
    CHECK(extraction.packet.meshes[0].indexCount == 12);
    const std::vector<SpriteVertex>& vertices = extraction.packet.meshVertices;
    CHECK(vertices[0].position == Vec3{0.0F, 1.0F, 0.0F});
    CHECK(vertices[0].uv == Vec2{0.0F, 1.0F}); // the bottom left of the box
    CHECK(vertices[1].uv == Vec2{0.0F, 0.0F}); // the top left
    CHECK(vertices[4].uv.x == Approx(1.0F));
    CHECK(vertices[0].color == std::array<u8, 4>{0, 255, 0, 128});

    // A changed outline is cut again; one that crosses itself is not drawn.
    PolygonRenderer& polygon = scene.world().get<PolygonRenderer>(pool);
    polygon.points = {{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 2.0F}};
    CHECK(frame(scene).packet.meshes.at(0).indexCount == 3);
    polygon.points = {{0.0F, 0.0F}, {1.0F, 0.0F}, {2.0F, 0.0F}};
    CHECK(frame(scene).packet.meshes.empty());
    CHECK(polygon.triangles.empty());
}

TEST_CASE("LineRenderer and PolygonRenderer: a dashed line, and an outline drawn over the fill",
          "[scene][shapes][dashes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    const ecs::Entity fence = scene.spawn();
    scene.add<Transform>(fence);
    scene.add<LineRenderer>(fence, LineRenderer{.points = {{0.0F, 0.0F}, {4.0F, 0.0F}},
                                                .texture = fixture.white,
                                                .dash = 1.0F,
                                                .gap = 1.0F});
    const ecs::Entity tile = scene.spawn();
    scene.add<Transform>(tile, Transform{.position = {-5.0F, 0.0F, 0.0F}});
    constexpr std::array kRed{std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}};
    const assets::Asset<renderer::Texture> border = fixture.registry.load<renderer::Texture>(
        "test://border", [&] { return renderer::Texture::create(*fixture.device, {1, 1}, kRed); });
    scene.add<PolygonRenderer>(
        tile, PolygonRenderer{.points = {{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 2.0F}, {0.0F, 2.0F}},
                              .texture = fixture.white,
                              .layer = 1,
                              .outlineWidth = 0.25F,
                              .outlineColor = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}});

    const RenderExtraction& extraction = frame(scene);

    // The line's two dashes are one mesh; the polygon is its fill, then its outline at the same layer.
    REQUIRE(extraction.packet.meshes.size() == 3);
    CHECK(extraction.packet.meshes[0].vertexCount == 8);
    const renderer::MeshDrawItem& fill = extraction.packet.meshes[1];
    const renderer::MeshDrawItem& outline = extraction.packet.meshes[2];
    CHECK(fill.vertexCount == 4);
    CHECK(outline.layer == 1);
    CHECK(outline.texture == fixture.white.get().handle());
    CHECK(extraction.packet.meshVertices[outline.firstVertex].color == std::array<u8, 4>{255, 0, 0, 255});
    // A loop of four mitered corners: an inner and an outer vertex at each, and the loop's end on the first.
    CHECK(outline.vertexCount == 10);

    // An outline takes its own texture, and still draws when the fill does not.
    PolygonRenderer& polygon = scene.world().get<PolygonRenderer>(tile);
    polygon.texture = {};
    polygon.outlineTexture = border;
    const RenderExtraction& crossed = frame(scene);
    REQUIRE(crossed.packet.meshes.size() == 2);
    CHECK(crossed.packet.meshes[1].texture == border.get().handle());
    polygon.outlineWidth = 0.0F;
    CHECK(frame(scene).packet.meshes.size() == 1);
}

TEST_CASE("TrailRenderer: points kept as the entity moves, fading and narrowing until they go",
          "[scene][shapes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    const ecs::Entity comet = scene.spawn();
    scene.add<Transform>(comet);
    scene.add<TrailRenderer>(comet, TrailRenderer{.lifetime = 1.0F,
                                                  .minDistance = 0.5F,
                                                  .maxPoints = 4,
                                                  .width = 1.0F,
                                                  .endWidth = 0.0F,
                                                  .texture = fixture.white});
    const auto moveTo = [&](f32 x) { scene.world().get<Transform>(comet).position.x = x; };
    const auto points = [&]() -> const std::vector<TrailPoint>& {
        return scene.world().get<TrailRenderer>(comet).points;
    };

    static_cast<void>(frame(scene)); // the entity's GlobalTransform comes at the end of its first frame
    CHECK(frame(scene, 0.1F).packet.meshes.empty()); // the entity and its first kept point: no ribbon yet
    REQUIRE(points().size() == 2);
    moveTo(0.2F);
    frame(scene, 0.1F);
    CHECK(points().size() == 2);                     // not far enough from the kept point to keep another
    CHECK(points()[0].position == Vec2{0.2F, 0.0F}); // the newest point follows the entity
    moveTo(1.0F);
    const RenderExtraction& moved = frame(scene, 0.1F);
    REQUIRE(points().size() == 3);
    CHECK(points()[1].position == Vec2{1.0F, 0.0F});
    CHECK(points()[2].age == Approx(0.2F));
    REQUIRE(moved.packet.meshes.size() == 1);
    // The entity's end is the full width, the oldest narrowed by its age. Going back along -x, the left side
    // is down.
    CHECK(moved.packet.meshVertices[0].position == Vec3{1.0F, -0.5F, 0.0F});
    CHECK(moved.packet.meshVertices[3].position.y == Approx(0.4F));
    moveTo(1.2F);
    frame(scene, 0.1F);
    CHECK(points().size() == 3);

    for (i32 step = 2; step < 8; ++step) {
        moveTo(static_cast<f32>(step));
        frame(scene, 0.01F);
    }
    CHECK(points().size() == 4); // maxPoints

    scene.world().get<TrailRenderer>(comet).emitting = false;
    frame(scene, 1.5F);
    CHECK(points().empty());
    CHECK(frame(scene, 0.1F).packet.meshes.empty());
}

TEST_CASE("Shapes: a steady frame allocates nothing", "[scene][shapes]") {
    Fixture fixture;
    Scene scene{"shapes"};
    addCamera(scene);
    std::vector<ecs::Entity> entities;
    for (usize index = 0; index < 8; ++index) {
        const ecs::Entity entity = scene.spawn();
        scene.add<Transform>(entity, Transform{.position = {static_cast<f32>(index) - 4.0F, 0.0F, 0.0F}});
        scene.add<LineRenderer>(entity, LineRenderer{.points = {{0.0F, 0.0F}, {1.0F, 1.0F}, {2.0F, 0.0F}},
                                                     .join = LineJoin::Round,
                                                     .cap = LineCap::Round,
                                                     .texture = fixture.white});
        scene.add<PolygonRenderer>(entity,
                                   PolygonRenderer{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}},
                                                   .texture = fixture.white,
                                                   .outlineWidth = 0.1F});
        const ecs::Entity dashed = scene.spawn();
        scene.add<Transform>(dashed, Transform{.position = {static_cast<f32>(index) - 4.0F, -2.0F, 0.0F}});
        scene.add<LineRenderer>(dashed, LineRenderer{.points = {{0.0F, 0.0F}, {1.0F, 1.0F}, {2.0F, 0.0F}},
                                                     .texture = fixture.white,
                                                     .dash = 0.3F,
                                                     .gap = 0.1F});
        scene.add<TrailRenderer>(entity,
                                 TrailRenderer{.lifetime = 10.0F, .maxPoints = 4, .texture = fixture.white});
        entities.push_back(entity);
    }
    const auto move = [&](f32 y) {
        for (const ecs::Entity entity : entities) {
            scene.world().get<Transform>(entity).position.y = y;
        }
    };
    for (i32 step = 0; step < 6; ++step) {
        move(0.5F * static_cast<f32>(step));
        static_cast<void>(frame(scene, 0.016F));
    }
    const usize meshes = scene.world().resource<RenderExtraction>().packet.meshes.size();
    CHECK(meshes == 40);

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        move(3.5F);
        static_cast<void>(frame(scene, 0.016F));
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.world().resource<RenderExtraction>().packet.meshes.size() == meshes);
}
