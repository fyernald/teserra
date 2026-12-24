// The five snapshots of #111, rendered by the real backend at 160x90 and compared with tests/golden/*.png:
// a clear, a vertex-colored triangle, a textured quad, sprites with blending and layers, and a tilemap.
// Scenes keep to pixel-aligned, nearest-sampled geometry, so a software rasterizer (llvmpipe in CI) and a
// hardware GPU agree within the default tolerance; the triangle's edges and interpolation get more room.

#include "snapshot.hpp"

#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/chunk_mesh_cache.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/buffer.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/shader.hpp>
#include <teserra/rhi/texture.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/physics_debug.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <catch2/catch_test_macros.hpp>
#include <snapshot_tests/shaders.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <span>
#include <vector>

using namespace teserra;
using namespace teserra::snapshot;

namespace {

// A camera at the origin showing `pixelsPerUnit` output pixels per world unit.
renderer::RenderView view(f32 pixelsPerUnit, Color clear) {
    renderer::RenderView result = renderer::renderView(
        renderer::Camera{.projection = renderer::Orthographic{.height = static_cast<f32>(kSnapshotSize.y) /
                                                                        pixelsPerUnit}},
        Mat4{1.0F}, kSnapshotSize);
    result.clearColor = clear;
    return result;
}

// An Rgba8Unorm texture of `width` x `height` texels, rows top first.
rhi::TextureHandle texture(rhi::Device& device, u32 width, u32 height, const std::vector<u8>& rgba) {
    const rhi::TextureHandle handle =
        *device.createTexture({.format = rhi::Format::Rgba8Unorm, .width = width, .height = height});
    device.writeTexture(handle, {.width = width, .height = height}, std::as_bytes(std::span(rgba)));
    return handle;
}

Mat4 at(f32 x, f32 y) {
    return scene::Transform{.position = {x, y, 0.0F}}.matrix();
}

} // namespace

TEST_CASE("Snapshot: clear", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        commands.beginRenderPass({.colorAttachments = {{.texture = snapshot.output().texture,
                                                        .loadOp = rhi::LoadOp::Clear,
                                                        .clearColor = {0.2F, 0.4F, 0.8F, 1.0F}}}});
        commands.endRenderPass();
    });
    checkSnapshot("clear", image);
}

TEST_CASE("Snapshot: vertex-colored triangle", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::ShaderModuleHandle vertex =
        *device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                    .blob = test::shaders::kVertexColorVert,
                                    .debugName = "Triangle vertex"});
    const rhi::ShaderModuleHandle fragment =
        *device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                    .blob = test::shaders::kVertexColorFrag,
                                    .debugName = "Triangle fragment"});
    constexpr std::array kBuffers{rhi::VertexBufferLayout{.stride = 28}};
    constexpr std::array kAttributes{
        rhi::VertexAttribute{.location = 0, .format = rhi::VertexFormat::Float3},
        rhi::VertexAttribute{.location = 1, .format = rhi::VertexFormat::Float4, .offset = 12},
    };
    const rhi::GraphicsPipelineHandle pipeline = *device.createGraphicsPipeline({
        .vertexShader = vertex,
        .fragmentShader = fragment,
        .vertexBuffers = kBuffers,
        .vertexAttributes = kAttributes,
        .targets = {.colorFormats = {rhi::Format::Rgba8Unorm}},
        .debugName = "Triangle",
    });
    // Normalized device coordinates, +Y up: red at the top, green bottom left, blue bottom right.
    constexpr std::array<f32, 21> kVertices{
        0.0F,  0.8F,  0.0F, 1.0F, 0.0F, 0.0F, 1.0F, //
        -0.8F, -0.8F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, //
        0.8F,  -0.8F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, //
    };
    const rhi::BufferHandle vertices = *device.createBuffer(
        {.sizeInBytes = sizeof(kVertices), .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    device.writeBuffer(vertices, 0, std::as_bytes(std::span(kVertices)));

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        commands.beginRenderPass({.colorAttachments = {{.texture = snapshot.output().texture,
                                                        .loadOp = rhi::LoadOp::Clear,
                                                        .clearColor = {0.0F, 0.0F, 0.0F, 1.0F}}}});
        commands.setViewport(
            {.width = static_cast<f32>(kSnapshotSize.x), .height = static_cast<f32>(kSnapshotSize.y)});
        commands.setScissor({.width = kSnapshotSize.x, .height = kSnapshotSize.y});
        commands.bindPipeline(pipeline);
        commands.bindVertexBuffer(0, vertices, 0);
        commands.draw({.vertexCount = 3});
        commands.endRenderPass();
    });
    // Rasterizers may differ by one step in interpolation and in a few edge pixels.
    checkSnapshot("triangle", image, {.channel = 3, .maxDifferingRatio = 0.02});

    device.destroy(vertices);
    device.destroy(pipeline);
    device.destroy(fragment);
    device.destroy(vertex);
}

TEST_CASE("Snapshot: textured quad", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    // 4x4 texels in four colors, a different one in the top-left corner (texel row 0 is the top).
    std::vector<u8> texels;
    for (u32 y = 0; y < 4; ++y) {
        for (u32 x = 0; x < 4; ++x) {
            const bool corner = x == 0 && y == 0;
            const bool even = (x + y) % 2 == 0;
            texels.insert(texels.end(), corner ? std::initializer_list<u8>{255, 40, 40, 255}
                                        : even ? std::initializer_list<u8>{240, 240, 240, 255}
                                               : std::initializer_list<u8>{30, 90, 200, 255});
        }
    }
    const rhi::TextureHandle checker = texture(device, 4, 4, texels);
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.1F, .g = 0.1F, .b = 0.12F, .a = 1.0F}));
    // 6 units = 60 pixels: each texel is a 15x15 block.
    packet.sprites.push_back({.world = at(0.0F, 0.0F), .size = {6.0F, 6.0F}, .texture = checker});

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    checkSnapshot("textured_quad", image);
    device.destroy(checker);
}

TEST_CASE("Snapshot: sprites with blending and layers", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F}));
    // Given out of draw order: layers decide.
    packet.sprites = {
        {.world = at(-3.0F, 0.0F),
         .size = {2.0F, 6.0F},
         .tint = {.r = 0.2F, .g = 1.0F, .b = 0.3F, .a = 0.5F},
         .texture = white,
         .layer = 1}, // translucent green over the red square
        {.world = at(-4.0F, 0.0F),
         .size = {4.0F, 4.0F},
         .tint = {.r = 1.0F, .g = 0.2F, .b = 0.2F, .a = 1.0F},
         .texture = white,
         .layer = 0},
        {.world = at(4.0F, 0.0F),
         .size = {4.0F, 4.0F},
         .tint = {.r = 0.3F, .g = 0.3F, .b = 0.9F, .a = 1.0F},
         .texture = white,
         .layer = 0},
        {.world = at(5.0F, 1.0F),
         .size = {3.0F, 3.0F},
         .tint = {.r = 0.6F, .g = 0.5F, .b = 0.0F, .a = 1.0F},
         .texture = white,
         .blend = renderer::SpriteBlend::Additive,
         .layer = 2}, // brightens the blue square
        {.world = at(0.0F, -3.0F),
         .size = {10.0F, 1.0F},
         .tint = {.r = 0.9F, .g = 0.9F, .b = 0.9F, .a = 1.0F},
         .texture = white,
         .layer = -1}, // under everything
    };

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    checkSnapshot("sprites", image);

    // Without lights and with a white ambient there is no lighting: emissive sprites change nothing, and
    // the frame is the same to the pixel.
    for (renderer::SpriteDrawItem& sprite : packet.sprites) {
        sprite.emissive = sprite.layer > 0;
    }
    REQUIRE_FALSE(packet.lit());
    const Image unlit = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    CHECK(unlit.rgba == image.rgba);
    device.destroy(white);
}

TEST_CASE("Snapshot: a 60x30 scene in every stretch mode, in a 160x90 output", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    // A scene pixel is a world unit. Colored squares in the four corners, a frame one pixel wide around the
    // edge, and a cross with a mark off its center: where the scene is cut, scaled or stretched shows, and so
    // does a flip. Every edge is on a whole scene pixel; at the scale of 8/3 of Fit and Stretch no texel
    // edge falls on the middle of an output pixel, so a software rasterizer and a GPU agree.
    const auto quad = [&](Vec2 position, Vec2 size, Color tint) {
        return renderer::SpriteDrawItem{
            .world = at(position.x, position.y), .size = size, .tint = tint, .texture = white};
    };
    renderer::FramePacket packet;
    packet.views.push_back(renderer::renderView(
        renderer::Camera{.projection = renderer::Orthographic{.height = 30.0F}}, Mat4{1.0F}, UVec2{60, 30}));
    packet.views[0].clearColor = {.r = 0.05F, .g = 0.08F, .b = 0.2F, .a = 1.0F};
    packet.sprites = {
        quad({-24.0F, 9.0F}, {6.0F, 6.0F}, {.r = 0.9F, .g = 0.1F, .b = 0.1F, .a = 1.0F}),
        quad({24.0F, 9.0F}, {6.0F, 6.0F}, {.r = 0.1F, .g = 0.8F, .b = 0.1F, .a = 1.0F}),
        quad({-24.0F, -9.0F}, {6.0F, 6.0F}, {.r = 0.2F, .g = 0.3F, .b = 1.0F, .a = 1.0F}),
        quad({24.0F, -9.0F}, {6.0F, 6.0F}, {.r = 0.9F, .g = 0.8F, .b = 0.1F, .a = 1.0F}),
        quad({0.0F, 0.0F}, {2.0F, 14.0F}, {.r = 0.9F, .g = 0.9F, .b = 0.9F, .a = 1.0F}),
        quad({0.0F, 0.0F}, {14.0F, 2.0F}, {.r = 0.9F, .g = 0.9F, .b = 0.9F, .a = 1.0F}),
        quad({10.0F, -3.0F}, {4.0F, 4.0F}, {.r = 0.9F, .g = 0.2F, .b = 0.8F, .a = 1.0F}),
        quad({0.0F, 14.5F}, {60.0F, 1.0F}, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}),
        quad({0.0F, -14.5F}, {60.0F, 1.0F}, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}),
        quad({-29.5F, 0.0F}, {1.0F, 28.0F}, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}),
        quad({29.5F, 0.0F}, {1.0F, 28.0F}, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}),
    };

    for (const renderer::StretchMode mode : {renderer::StretchMode::Integer, renderer::StretchMode::Fit,
                                             renderer::StretchMode::Fill, renderer::StretchMode::Stretch}) {
        snapshot.app().renderer().setSceneTarget(
            {.resolution = {60, 30},
             .letterboxColor = {.r = 0.3F, .g = 0.0F, .b = 0.3F, .a = 1.0F},
             .stretch = mode});
        const Image image = snapshot.render([&](rhi::CommandList& commands) {
            snapshot.app().renderer().render(packet, snapshot.output(), commands);
        });
        checkSnapshot(std::format("stretch_{}", renderer::stretchModeName(mode)), image);
    }
    device.destroy(white);
}

TEST_CASE("Snapshot: 2D lights, colored and overlapping, over an arena in the dark", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    const auto quad = [&](Vec2 position, Vec2 size, Color tint, bool emissive = false, i16 layer = 0) {
        return renderer::SpriteDrawItem{.world = at(position.x, position.y),
                                        .size = size,
                                        .tint = tint,
                                        .texture = white,
                                        .layer = layer,
                                        .emissive = emissive};
    };
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}));
    packet.sprites = {
        // The ground, so the lights show on a sprite as well as on the cleared background.
        quad({0.0F, -1.0F}, {14.0F, 5.0F}, {.r = 0.8F, .g = 0.8F, .b = 0.8F, .a = 1.0F}),
        // Two posts alike but for emissive, outside every light.
        quad({4.5F, -1.0F}, {1.0F, 3.0F}, {.r = 0.9F, .g = 0.7F, .b = 0.2F, .a = 1.0F}, false, 1),
        quad({6.0F, -1.0F}, {1.0F, 3.0F}, {.r = 0.9F, .g = 0.7F, .b = 0.2F, .a = 1.0F}, true, 1),
    };
    packet.ambient = {.r = 0.08F, .g = 0.08F, .b = 0.12F, .a = 1.0F};
    packet.lightScale = 1.0F;
    // Off the center on purpose: a flipped light buffer shows.
    packet.lights = {
        {.position = {-4.0F, 1.5F, 0.0F}, .radius = 3.5F, .color = {1.0F, 0.1F, 0.1F}, .falloff = 1.0F},
        {.position = {-2.0F, 1.5F, 0.0F}, .radius = 3.5F, .color = {0.1F, 1.0F, 0.1F}, .falloff = 1.0F},
        {.position = {-3.0F, -0.5F, 0.0F}, .radius = 3.5F, .color = {0.2F, 0.2F, 1.0F}, .falloff = 1.0F},
        // Brighter than 1 and sharper: a hot center that the 8-bit scene target cuts off at its own color.
        {.position = {2.0F, -2.0F, 0.0F}, .radius = 2.0F, .color = {3.0F, 2.5F, 1.5F}, .falloff = 2.0F},
    };

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    // Smooth gradients: rasterizers and blending differ by a step or two.
    checkSnapshot("lights", image, {.channel = 6, .maxDifferingRatio = 0.02});

    // The debug view: the light buffer itself, at the default half size.
    packet.lightScale = 0.5F;
    packet.showLightBuffer = true;
    const Image buffer = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    checkSnapshot("light_buffer", buffer, {.channel = 6, .maxDifferingRatio = 0.02});
    device.destroy(white);
}

TEST_CASE("Snapshot: pixel-art lights, in texels fixed in the world", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    renderer::FramePacket packet;
    // 10 pixels a unit, so light texels of half a unit are 5 pixels wide.
    packet.views.push_back(view(10.0F, {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F}));
    packet.sprites = {{.world = at(0.0F, -1.0F),
                       .size = {14.0F, 5.0F},
                       .tint = {.r = 0.8F, .g = 0.8F, .b = 0.8F, .a = 1.0F},
                       .texture = white}};
    packet.ambient = {.r = 0.08F, .g = 0.08F, .b = 0.12F, .a = 1.0F};
    packet.lightPixelsPerUnit = 2.0F;
    // Off the center on purpose: a flipped or shifted light buffer shows.
    packet.lights = {
        {.position = {-4.0F, 1.5F, 0.0F}, .radius = 3.5F, .color = {1.0F, 0.3F, 0.1F}, .falloff = 1.0F},
        {.position = {2.5F, -1.5F, 0.0F}, .radius = 3.0F, .color = {0.3F, 0.5F, 1.0F}, .falloff = 1.0F},
    };
    const auto render = [&] {
        return snapshot.render([&](rhi::CommandList& commands) {
            snapshot.app().renderer().render(packet, snapshot.output(), commands);
        });
    };
    const Image smooth = render();
    checkSnapshot("lights_pixel", smooth, {.channel = 6, .maxDifferingRatio = 0.02});

    packet.lightBands = 4;
    packet.lightDither = true;
    const Image dithered = render();
    checkSnapshot("lights_pixel_dithered", dithered, {.channel = 6, .maxDifferingRatio = 0.02});

    // No shimmer: a camera moved by one screen pixel (a fifth of a light texel) moves the whole picture by
    // one pixel, dither and all, because the texels stay where they are in the world.
    renderer::RenderView moved =
        renderer::renderView(renderer::Camera{.projection = renderer::Orthographic{.height = 9.0F}},
                             at(0.1F, 0.0F), kSnapshotSize);
    moved.clearColor = packet.views[0].clearColor;
    for (const bool dither : {false, true}) {
        packet.lightBands = dither ? 4U : 0U;
        packet.lightDither = dither;
        const Image& before = dither ? dithered : smooth;
        const renderer::RenderView still = packet.views[0];
        packet.views[0] = moved;
        const Image after = render();
        packet.views[0] = still;
        REQUIRE(after.rgba.size() == before.rgba.size());
        usize differing = 0;
        for (u32 y = 0; y < after.height; ++y) {
            for (u32 x = 0; x + 1 < after.width; ++x) {
                for (u32 channel = 0; channel < 3; ++channel) {
                    const usize now = ((((y * after.width) + x) * 4) + channel);
                    const int difference =
                        static_cast<int>(after.rgba[now]) - static_cast<int>(before.rgba[now + 4]);
                    differing += std::abs(difference) > 2 ? 1U : 0U;
                }
            }
        }
        CAPTURE(dither);
        // Only the odd pixel on a sprite's edge may round the other way.
        CHECK(differing < 40);
    }
    device.waitIdle();
    device.destroy(white);
}

TEST_CASE("Snapshot: bloom around light above 1 in an HDR scene, tone mapped", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.02F, .g = 0.02F, .b = 0.03F, .a = 1.0F}));
    packet.sprites = {
        // Off the center, so a flipped bloom shows: a post lit far past 1, and one that stays below it.
        // Their edges lie between pixels: on a pixel's center, drivers would disagree about who covers it.
        {.world = at(-4.0F, 1.5F),
         .size = {1.6F, 1.6F},
         .tint = {.r = 1.0F, .g = 0.6F, .b = 0.2F, .a = 1.0F},
         .texture = white},
        {.world = at(4.0F, -1.5F),
         .size = {1.6F, 1.6F},
         .tint = {.r = 0.3F, .g = 0.5F, .b = 0.9F, .a = 1.0F},
         .texture = white},
    };
    packet.ambient = {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F};
    packet.lightScale = 1.0F;
    packet.lights = {{.position = {-4.0F, 1.5F, 0.0F}, .radius = 3.0F, .color = {6.0F, 5.0F, 4.0F}}};
    packet.post.bloom = {.enabled = true, .threshold = 1.0F, .knee = 0.2F, .intensity = 1.5F, .levels = 4};

    renderer::Renderer& renderer = snapshot.app().renderer();
    renderer.setSceneTarget({.hdr = true});
    const Image image = snapshot.render(
        [&](rhi::CommandList& commands) { renderer.render(packet, snapshot.output(), commands); });
    renderer.setSceneTarget({});
    // Wide, smooth gradients.
    checkSnapshot("bloom", image, {.channel = 8, .maxDifferingRatio = 0.03});
    device.destroy(white);
}

TEST_CASE("Snapshot: the lens bends the picture and parts red from blue in whole steps", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.05F, .g = 0.05F, .b = 0.07F, .a = 1.0F}));
    // Thin upright and level bars, so that every shift shows. At 10 pixels a unit their edges lie on whole
    // pixels: an edge through a pixel's center would be rounded either way by different rasterizers.
    for (int i = -7; i <= 7; ++i) {
        packet.sprites.push_back({.world = at(static_cast<f32>(i) * 1.1F, 0.0F),
                                  .size = {0.2F, 10.0F},
                                  .tint = {.r = 0.9F, .g = 0.9F, .b = 0.9F, .a = 1.0F},
                                  .texture = white});
    }
    for (int i = -3; i <= 3; ++i) {
        packet.sprites.push_back({.world = at(0.0F, static_cast<f32>(i) * 1.2F),
                                  .size = {18.0F, 0.2F},
                                  .tint = {.r = 0.2F, .g = 0.7F, .b = 0.4F, .a = 1.0F},
                                  .texture = white});
    }
    packet.post.pixelStep = 2;
    packet.post.aberration = {.enabled = true, .offset = 8.0F};
    packet.post.distortion.enabled = true;
    packet.post.distortion.ringWidth = 0.1F;
    packet.post.distortion.shockwaves[0] = {.center = {0.3F, 0.4F}, .radius = 0.22F, .strength = 14.0F};
    packet.post.distortion.hazes[0] = {.center = {0.75F, 0.65F}, .radius = 0.3F, .strength = 8.0F};
    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    checkSnapshot("lens", image, {.channel = 8, .maxDifferingRatio = 0.03});
    device.destroy(white);
}

TEST_CASE("Snapshot: color grade and vignette over a scene", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    const rhi::TextureHandle white = texture(device, 1, 1, {255, 255, 255, 255});
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.4F, .g = 0.4F, .b = 0.4F, .a = 1.0F}));
    packet.sprites = {
        {.world = at(-3.0F, 0.0F),
         .size = {4.0F, 4.0F},
         .tint = {.r = 0.8F, .g = 0.2F, .b = 0.1F, .a = 1.0F},
         .texture = white},
        {.world = at(3.0F, 0.0F),
         .size = {4.0F, 4.0F},
         .tint = {.r = 0.1F, .g = 0.7F, .b = 0.3F, .a = 1.0F},
         .texture = white},
    };
    const auto draw = [&] {
        return snapshot.render([&](rhi::CommandList& commands) {
            snapshot.app().renderer().render(packet, snapshot.output(), commands);
        });
    };

    packet.post.vignette = {.enabled = true,
                            .intensity = 0.9F,
                            .radius = 0.3F,
                            .softness = 0.6F,
                            .color = {.r = 0.0F, .g = 0.0F, .b = 0.2F, .a = 1.0F}};
    checkSnapshot("vignette", draw(), {.channel = 6, .maxDifferingRatio = 0.02});

    // Both: the vignette lands on the graded copy, which is what is presented.
    packet.post.colorGrade = {.enabled = true,
                              .exposure = 0.3F,
                              .contrast = 1.2F,
                              .saturation = 0.35F,
                              .tint = {.r = 0.8F, .g = 0.9F, .b = 1.0F, .a = 1.0F}};
    checkSnapshot("color_grade", draw(), {.channel = 6, .maxDifferingRatio = 0.02});
    device.destroy(white);
}

TEST_CASE("Snapshot: the shapes that cover the picture in a change of scene", "[snapshot][gpu][fade]") {
    SnapshotRenderer snapshot;
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.2F, .g = 0.6F, .b = 0.9F, .a = 1.0F}));
    const auto draw = [&](const renderer::ScreenFade& fade) {
        packet.post.fade = fade;
        return snapshot.render([&](rhi::CommandList& commands) {
            snapshot.app().renderer().render(packet, snapshot.output(), commands);
        });
    };
    const Image clear = draw({});
    const Image covered = draw({.amount = 1.0F});
    REQUIRE(clear.rgba != covered.rgba);

    using enum renderer::ScreenFadeShape;
    // Up and to the right, so a flipped axis shows; a point off the center.
    constexpr renderer::ScreenFade kWipe{
        .amount = 0.4F, .shape = Wipe, .direction = {1.0F, 1.0F}, .softness = 0.2F};
    constexpr renderer::ScreenFade kIris{.amount = 0.6F, .shape = Iris, .center = {0.3F, 0.25F}};
    constexpr renderer::ScreenFade kDissolve{.amount = 0.5F, .shape = Dissolve};
    checkSnapshot("fade_wipe", draw(kWipe), {.channel = 6, .maxDifferingRatio = 0.02});
    checkSnapshot("fade_iris", draw(kIris), {.channel = 6, .maxDifferingRatio = 0.02});
    checkSnapshot("fade_dissolve", draw(kDissolve), {.channel = 6, .maxDifferingRatio = 0.02});

    // Each covers all of the picture at 1 and nothing at the end of 0, both ways.
    for (renderer::ScreenFade fade : {kWipe, kIris, kDissolve}) {
        for (const bool uncover : {false, true}) {
            fade.uncover = uncover;
            fade.amount = 1.0F;
            CHECK(draw(fade).rgba == covered.rgba);
            fade.amount = 0.00001F;
            CHECK(draw(fade).rgba == clear.rgba);
        }
    }
    // Leaving, a wipe has uncovered the side that it covered first.
    const Image leaving = draw({.amount = 0.5F, .shape = Wipe, .uncover = true});
    const Image coming = draw({.amount = 0.5F, .shape = Wipe});
    const auto pixel = [](const Image& image, u32 x) {
        const usize at = ((usize{image.height / 2} * image.width) + x) * 4;
        return std::array{image.rgba[at], image.rgba[at + 1], image.rgba[at + 2]};
    };
    CHECK(pixel(coming, 2) == pixel(covered, 2));
    CHECK(pixel(coming, 157) == pixel(clear, 157));
    CHECK(pixel(leaving, 2) == pixel(clear, 2));
    CHECK(pixel(leaving, 157) == pixel(covered, 157));
    // An iris opens from the point it closed on.
    const Image opening = draw({.amount = 0.5F, .shape = Iris, .uncover = true});
    CHECK(pixel(opening, 80) == pixel(clear, 80));
    CHECK(pixel(opening, 2) == pixel(covered, 2));
}

TEST_CASE("Snapshot: a picture gives the order in which a change of scene covers the screen",
          "[snapshot][gpu][fade]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.app().device();
    // 4 by 2 grays; the two rows differ, so a flipped picture shows.
    constexpr std::array<u8, 8> kGrays{0, 64, 128, 255, 255, 192, 128, 0};
    std::vector<u8> texels;
    for (const u8 gray : kGrays) {
        texels.insert(texels.end(), {gray, gray, gray, 255});
    }
    const auto texture = [&](rhi::Format format) {
        Result<renderer::Texture> created =
            renderer::Texture::create(device, {4, 2}, std::as_bytes(std::span(texels)), format, "grays");
        REQUIRE(created);
        return std::move(*created);
    };
    const renderer::Texture srgb = texture(rhi::Format::Rgba8Srgb);
    const renderer::Texture linear = texture(rhi::Format::Rgba8Unorm);

    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.2F, .g = 0.6F, .b = 0.9F, .a = 1.0F}));
    const auto draw = [&](const renderer::ScreenFade& fade) {
        packet.post.fade = fade;
        return snapshot.render([&](rhi::CommandList& commands) {
            snapshot.app().renderer().render(packet, snapshot.output(), commands);
        });
    };
    const Image clear = draw({});
    const Image covered = draw({.amount = 1.0F});
    const auto pixel = [](const Image& image, u32 x, u32 y) {
        const usize at = ((usize{y} * image.width) + x) * 4;
        return std::array{image.rgba[at], image.rgba[at + 1], image.rgba[at + 2]};
    };

    constexpr auto kPicture = renderer::ScreenFadeShape::Picture;
    // Softer than what follows: GPUs filter so few texels in coarser steps than llvmpipe, and a sharp edge
    // shows each step.
    renderer::ScreenFade fade{.amount = 0.5F, .shape = kPicture, .softness = 0.5F, .picture = srgb.handle()};
    const Image half = draw(fade);
    checkSnapshot("fade_picture", half, {.channel = 6, .maxDifferingRatio = 0.02});
    const u32 right = half.width - 3;
    const u32 bottom = half.height - 3;
    CHECK(pixel(half, 2, 2) == pixel(covered, 2, 2)); // black, at the top left
    CHECK(pixel(half, right, 2) == pixel(clear, right, 2));
    CHECK(pixel(half, 2, bottom) == pixel(clear, 2, bottom));
    CHECK(pixel(half, right, bottom) == pixel(covered, right, bottom));
    fade.softness = 0.05F;
    // The gray 64 is a quarter of the way in both formats: covered well before 0.4, and not at 0.1.
    const u32 quarter = half.width * 3 / 8;
    for (const renderer::Texture* const picture : {&srgb, &linear}) {
        fade.picture = picture->handle();
        fade.pictureSrgb = picture == &srgb;
        fade.amount = 0.4F;
        CHECK(pixel(draw(fade), quarter, 2) == pixel(covered, quarter, 2));
        fade.amount = 0.1F;
        CHECK(pixel(draw(fade), quarter, 2) == pixel(clear, quarter, 2));
        // All of it at 1 and nothing at the end of 0, both ways.
        for (const bool uncover : {false, true}) {
            fade.uncover = uncover;
            fade.amount = 1.0F;
            CHECK(draw(fade).rgba == covered.rgba);
            fade.amount = 0.00001F;
            CHECK(draw(fade).rgba == clear.rgba);
        }
        fade.uncover = false;
    }
    // Uncovered in the order it was covered in: black first.
    const Image leaving = draw(
        {.amount = 0.5F, .shape = kPicture, .uncover = true, .softness = 0.05F, .picture = srgb.handle()});
    CHECK(pixel(leaving, 2, 2) == pixel(clear, 2, 2));
    CHECK(pixel(leaving, right, 2) == pixel(covered, right, 2));
    // Without a picture it is a plain fade.
    CHECK(draw({.amount = 0.5F, .shape = kPicture}).rgba == draw({.amount = 0.5F}).rgba);
}

TEST_CASE("Snapshot: tilemap", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    // Two 8x8 tiles side by side: a two-tone checker and a framed block.
    std::vector<u8> texels;
    for (u32 y = 0; y < 8; ++y) {
        for (u32 x = 0; x < 16; ++x) {
            if (x < 8) {
                const bool light = ((x / 4) + (y / 4)) % 2 == 0;
                texels.insert(texels.end(), light ? std::initializer_list<u8>{120, 110, 150, 255}
                                                  : std::initializer_list<u8>{70, 62, 90, 255});
            } else {
                const bool frame = x == 8 || x == 15 || y == 0 || y == 7;
                texels.insert(texels.end(), frame ? std::initializer_list<u8>{40, 30, 20, 255}
                                                  : std::initializer_list<u8>{230, 180, 60, 255});
            }
        }
    }
    const assets::Asset<renderer::Texture> atlas =
        app.assets().load<renderer::Texture>("snapshot://tiles", [&] {
            return renderer::Texture::create(app.device(), {16, 8}, std::as_bytes(std::span(texels)),
                                             rhi::Format::Rgba8Unorm, "Tiles");
        });
    REQUIRE(atlas.isReady());
    const assets::Asset<scene::Tileset> tileset = app.assets().load<scene::Tileset>(
        "snapshot://tileset", [&] { return scene::Tileset::grid(atlas, {.cellSize = {8, 8}, .count = 2}); });
    renderer::ChunkMeshCache chunkMeshes(app.device());
    {
        scene::Scene level("tilemap");
        // 8 pixels per unit, so each 8x8 tile covers exactly 8x8 pixels.
        const ecs::Entity camera = level.spawn();
        level.add<scene::Transform>(camera);
        level.add<scene::Camera>(camera,
                                 scene::Camera{.projection = scene::Orthographic{.height = 90.0F / 8.0F},
                                               .clearColor = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}});
        scene::Tilemap map;
        scene::TilemapLayer& ground = map.addLayer("ground");
        for (int y = 0; y < 10; ++y) {
            for (int x = 0; x < 20; ++x) {
                if ((x * 3 + y * 5) % 7 != 0) { // leave some holes
                    ground.setTile({x, y}, (x + y) % 3 == 0 ? 2 : 1);
                }
            }
        }
        const ecs::Entity tiles = level.spawn();
        level.add<scene::Transform>(tiles, scene::Transform{.position = {-10.0F, -5.0F, 0.0F}});
        level.add<scene::Tilemap>(tiles, std::move(map));
        level.add<scene::TilemapRenderer>(tiles, scene::TilemapRenderer{.tileset = tileset});

        auto& extraction = level.world().resource<scene::RenderExtraction>();
        extraction.targetSize = kSnapshotSize;
        extraction.chunkMeshes = &chunkMeshes;
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        REQUIRE(extraction.packet.tilemapChunks.size() == 1);

        const Image image = snapshot.render([&](rhi::CommandList& commands) {
            app.renderer().render(extraction.packet, snapshot.output(), commands);
        });
        checkSnapshot("tilemap", image);
    }
    app.device().waitIdle();
}

TEST_CASE("Snapshot: text from the default font's MSDF atlas", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    REQUIRE(app.defaultFont().isLoaded());
    {
        scene::Scene level("text");
        level.world().insertResource<scene::DefaultFont>(scene::DefaultFont{.font = app.defaultFont()});
        const ecs::Entity camera = level.spawn();
        level.add<scene::Transform>(camera);
        level.add<scene::Camera>(camera,
                                 scene::Camera{.projection = scene::Orthographic{.height = 9.0F},
                                               .clearColor = {.r = 0.05F, .g = 0.05F, .b = 0.1F, .a = 1.0F}});
        const auto add = [&](Vec3 position, scene::Text text) {
            const ecs::Entity entity = level.spawn();
            level.add<scene::Transform>(entity, scene::Transform{.position = position});
            level.add<scene::Text>(entity, std::move(text));
        };
        add({0.0F, 3.8F, 0.0F},
            scene::Text{
                .text = "Teserra", .size = 2.5F, .align = scene::TextAlign::Center, .pivot = {0.5F, 0.0F}});
        add({-7.5F, 0.4F, 0.0F}, scene::Text{.text = "Small text, 0.6 units per em",
                                             .size = 0.6F,
                                             .color = {.r = 1.0F, .g = 0.8F, .b = 0.3F, .a = 1.0F}});
        add({-7.5F, -1.2F, 0.0F}, scene::Text{.text = "AV To Wa: kerning, wrapping at a width of nine units",
                                              .size = 0.8F,
                                              .color = {.r = 0.6F, .g = 0.85F, .b = 1.0F, .a = 1.0F},
                                              .wrapWidth = 9.0F});

        auto& extraction = level.world().resource<scene::RenderExtraction>();
        extraction.targetSize = kSnapshotSize;
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        REQUIRE(extraction.packet.sprites.size() > 60);

        const Image image = snapshot.render([&](rhi::CommandList& commands) {
            app.renderer().render(extraction.packet, snapshot.output(), commands);
        });
        // Text edges are all anti-aliasing from fwidth(), which software (llvmpipe) and hardware rasterizers
        // compute slightly differently: about 0.5% of the pixels differ by up to 6/255 between them.
        checkSnapshot("text", image, {.channel = 10, .maxDifferingRatio = 0.02});
    }
    app.device().waitIdle();
}

TEST_CASE("Snapshot: particles, additive and alpha, over their lives", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    // A soft round dot, 16 x 16, brightest at the center.
    std::vector<u8> texels;
    for (u32 y = 0; y < 16; ++y) {
        for (u32 x = 0; x < 16; ++x) {
            const f32 dx = (static_cast<f32>(x) + 0.5F - 8.0F) / 8.0F;
            const f32 dy = (static_cast<f32>(y) + 0.5F - 8.0F) / 8.0F;
            const f32 falloff = std::max(0.0F, 1.0F - std::sqrt((dx * dx) + (dy * dy)));
            texels.insert(texels.end(), {255, 255, 255, static_cast<u8>(falloff * 255.0F)});
        }
    }
    const assets::Asset<renderer::Texture> dot = app.assets().load<renderer::Texture>("snapshot://dot", [&] {
        return renderer::Texture::create(app.device(), {16, 16}, std::as_bytes(std::span(texels)),
                                         rhi::Format::Rgba8Unorm, "Dot");
    });
    REQUIRE(dot.isReady());
    {
        scene::Scene level("particles");
        const ecs::Entity camera = level.spawn();
        level.add<scene::Transform>(camera);
        level.add<scene::Camera>(
            camera, scene::Camera{.projection = scene::Orthographic{.height = 9.0F},
                                  .clearColor = {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F}});
        // An additive fountain under gravity on the left, alpha-blended smoke rising on the right.
        const ecs::Entity fountain = level.spawn();
        level.add<scene::Transform>(fountain, scene::Transform{.position = {-3.5F, -3.0F, 0.0F}});
        level.add<scene::ParticleEmitter>(
            fountain, scene::ParticleEmitter{.texture = dot,
                                             .rate = 60.0F,
                                             .lifetime = 1.6F,
                                             .speed = 6.0F,
                                             .speedJitter = 1.0F,
                                             .direction = math::radians(90.0F),
                                             .spread = math::radians(30.0F),
                                             .gravity = {0.0F, -6.0F},
                                             .startSize = 0.5F,
                                             .endSize = 0.1F,
                                             .startColor = {.r = 0.3F, .g = 0.7F, .b = 1.0F, .a = 1.0F},
                                             .endColor = {.r = 0.1F, .g = 0.2F, .b = 1.0F, .a = 0.0F},
                                             .seed = 7});
        const ecs::Entity smoke = level.spawn();
        level.add<scene::Transform>(smoke, scene::Transform{.position = {3.5F, -3.0F, 0.0F}});
        level.add<scene::ParticleEmitter>(
            smoke, scene::ParticleEmitter{.texture = dot,
                                          .rate = 25.0F,
                                          .lifetime = 2.5F,
                                          .speed = 1.2F,
                                          .direction = math::radians(90.0F),
                                          .spread = math::radians(40.0F),
                                          .spawnArea = {0.4F, 0.0F},
                                          .startSize = 0.6F,
                                          .endSize = 2.2F,
                                          .startColor = {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 0.7F},
                                          .endColor = {.r = 0.3F, .g = 0.3F, .b = 0.3F, .a = 0.0F},
                                          .blend = renderer::SpriteBlend::Alpha,
                                          .seed = 11});
        // Two seconds at a fixed 60 Hz: the same particles on every machine.
        for (int frame = 0; frame < 120; ++frame) {
            level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
            level.run(ecs::Phase::PostUpdate);
        }
        auto& extraction = level.world().resource<scene::RenderExtraction>();
        extraction.targetSize = kSnapshotSize;
        level.run(ecs::Phase::Extract);
        REQUIRE(extraction.packet.sprites.size() > 100);

        const Image image = snapshot.render([&](rhi::CommandList& commands) {
            app.renderer().render(extraction.packet, snapshot.output(), commands);
        });
        // Soft, overlapping, blended dots: rasterizers differ by a step or two on their edges.
        checkSnapshot("particles", image, {.channel = 6, .maxDifferingRatio = 0.02});
    }
    app.device().waitIdle();
}

TEST_CASE("Snapshot: particles turned and spinning", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    // A 4 x 4 corner shape, so a turn shows: the left column and the bottom row.
    std::vector<u8> texels;
    for (u32 y = 0; y < 4; ++y) {
        for (u32 x = 0; x < 4; ++x) {
            const bool solid = x == 0 || y == 3;
            texels.insert(texels.end(), {255, 200, 80, static_cast<u8>(solid ? 255 : 0)});
        }
    }
    const assets::Asset<renderer::Texture> corner =
        app.assets().load<renderer::Texture>("snapshot://corner", [&] {
            return renderer::Texture::create(app.device(), {4, 4}, std::as_bytes(std::span(texels)),
                                             rhi::Format::Rgba8Unorm, "Corner");
        });
    REQUIRE(corner.isReady());
    {
        scene::Scene level("turned particles");
        const ecs::Entity camera = level.spawn();
        level.add<scene::Transform>(camera);
        level.add<scene::Camera>(
            camera, scene::Camera{.projection = scene::Orthographic{.height = 9.0F},
                                  .clearColor = {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F}});
        // A row of still particles, each turned an eighth further, and one that has been spinning.
        for (int i = 0; i < 6; ++i) {
            const ecs::Entity still = level.spawn();
            level.add<scene::Transform>(
                still, scene::Transform{.position = {(static_cast<f32>(i) * 2.2F) - 5.5F, 1.5F, 0.0F}});
            level.add<scene::ParticleEmitter>(
                still, scene::ParticleEmitter{.texture = corner,
                                              .rate = 0.0F,
                                              .lifetime = 10.0F,
                                              .speed = 0.0F,
                                              .startSize = 1.4F,
                                              .endSize = 1.4F,
                                              .endColor = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                                              .blend = renderer::SpriteBlend::Alpha,
                                              .startAngle = math::radians(45.0F) * static_cast<f32>(i)});
        }
        const ecs::Entity spinning = level.spawn();
        level.add<scene::Transform>(spinning, scene::Transform{.position = {0.0F, -1.8F, 0.0F}});
        level.add<scene::ParticleEmitter>(
            spinning, scene::ParticleEmitter{.texture = corner,
                                             .rate = 0.0F,
                                             .lifetime = 10.0F,
                                             .speed = 0.0F,
                                             .startSize = 2.0F,
                                             .endSize = 2.0F,
                                             .endColor = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                                             .blend = renderer::SpriteBlend::Alpha,
                                             .angularVelocity = math::radians(60.0F)});
        level.run(ecs::Phase::PostUpdate); // the transforms
        for (auto [entity, emitter] : level.world().view<scene::ParticleEmitter>()) {
            emitter.burst(1);
        }
        // Half a second at a fixed 60 Hz: the spinning one is 29 or 30 degrees along on every machine.
        for (int frame = 0; frame < 31; ++frame) {
            level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
            level.run(ecs::Phase::PostUpdate);
        }
        auto& extraction = level.world().resource<scene::RenderExtraction>();
        extraction.targetSize = kSnapshotSize;
        level.run(ecs::Phase::Extract);
        REQUIRE(extraction.packet.sprites.size() == 7);

        const Image image = snapshot.render([&](rhi::CommandList& commands) {
            app.renderer().render(extraction.packet, snapshot.output(), commands);
        });
        checkSnapshot("particles_turned", image, {.channel = 6, .maxDifferingRatio = 0.02});
    }
    app.device().waitIdle();
}

TEST_CASE("Snapshot: sprite flash", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    rhi::Device& device = snapshot.device();
    // A 2x2 texture: opaque white on one diagonal, nothing on the other.
    const rhi::TextureHandle checks =
        texture(device, 2, 2, {255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255});
    const Color blue{.r = 0.1F, .g = 0.2F, .b = 0.8F, .a = 1.0F};
    renderer::FramePacket packet;
    packet.views.push_back(view(10.0F, {.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F}));
    const auto sprite = [&](f32 x, f32 y, Color tint, Color flash, renderer::SpriteBlend blend) {
        packet.sprites.push_back({.world = at(x, y),
                                  .size = {3.0F, 3.0F},
                                  .tint = tint,
                                  .flash = flash,
                                  .texture = checks,
                                  .blend = blend});
    };
    const renderer::SpriteBlend alpha = renderer::SpriteBlend::Alpha;
    // No flash, half a red one, a full white one.
    sprite(-5.0F, 2.0F, blue, {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F}, alpha);
    sprite(0.0F, 2.0F, blue, {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.5F}, alpha);
    sprite(5.0F, 2.0F, blue, {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}, alpha);
    // The flash keeps the sprite's alpha, straight and premultiplied.
    sprite(-5.0F, -2.0F, {.r = 0.1F, .g = 0.2F, .b = 0.8F, .a = 0.5F},
           {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}, alpha);
    sprite(0.0F, -2.0F, {.r = 0.05F, .g = 0.1F, .b = 0.4F, .a = 0.5F},
           {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}, renderer::SpriteBlend::Premultiplied);

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        snapshot.app().renderer().render(packet, snapshot.output(), commands);
    });
    checkSnapshot("flash", image);
    device.destroy(checks);
}

TEST_CASE("Snapshot: UI anchored layout with clipping", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    scene::Scene level("ui");
    const auto white = app.assets().load<renderer::Texture>("snapshot://ui-white", [&] {
        const std::array<std::byte, 4> texel{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return renderer::Texture::create(snapshot.device(), {1, 1}, texel);
    });
    // 90 UI units tall: one unit is a pixel of the 160x90 output.
    level.world().resource<scene::UiScreen>() = {.outputSize = kSnapshotSize, .windowSize = kSnapshotSize};
    level.world().resource<scene::UiSettings>() = {.referenceHeight = 90.0F};
    const auto add = [&](const scene::UiRect& rect, Color color, ecs::Entity parent = {}) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::UiRect>(entity, rect);
        level.add<scene::SpriteRenderer>(entity, scene::SpriteRenderer{.texture = white, .tint = color});
        if (!parent.isNull()) {
            scene::setParent(level.world(), entity, parent);
        }
        return entity;
    };
    // A rect in each corner, and a panel in the middle that clips an overflowing child.
    add(scene::UiRect::anchored({0.0F, 1.0F}, {4.0F, -4.0F}, {30.0F, 12.0F}),
        {.r = 1.0F, .g = 0.0F, .b = 0.0F});
    add(scene::UiRect::anchored({1.0F, 1.0F}, {-4.0F, -4.0F}, {20.0F, 20.0F}),
        {.r = 0.0F, .g = 1.0F, .b = 0.0F});
    add(scene::UiRect::anchored({0.0F, 0.0F}, {4.0F, 4.0F}, {20.0F, 8.0F}),
        {.r = 0.0F, .g = 0.0F, .b = 1.0F});
    add(scene::UiRect::anchored({1.0F, 0.0F}, {-4.0F, 4.0F}, {40.0F, 6.0F}),
        {.r = 1.0F, .g = 1.0F, .b = 0.0F});
    scene::UiRect panel{.size = {60.0F, 30.0F}};
    panel.clipChildren = true;
    const ecs::Entity window = add(panel, {.r = 0.1F, .g = 0.1F, .b = 0.1F});
    add(scene::UiRect::anchored({1.0F, 0.0F}, {10.0F, -10.0F}, {30.0F, 25.0F}),
        {.r = 1.0F, .g = 1.0F, .b = 1.0F}, window);
    level.run(ecs::Phase::PostUpdate); // lays out; new UiResolved components
    level.run(ecs::Phase::PostUpdate);
    auto& extraction = level.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kSnapshotSize;
    level.run(ecs::Phase::Extract);
    // The scene behind: cleared dark by a world view.
    extraction.packet.views.push_back(view(10.0F, {.r = 0.02F, .g = 0.02F, .b = 0.05F, .a = 1.0F}));

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        app.renderer().render(extraction.packet, snapshot.output(), commands);
    });
    checkSnapshot("ui_layout", image);
}

TEST_CASE("Snapshot: UI nine-slice panels and bars", "[snapshot][gpu]") {
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    scene::Scene level("widgets");
    // A 5x5 panel: a red corner texel, green edges, a blue middle, so stretching would show.
    std::vector<std::byte> texels(usize{5} * 5 * 4);
    for (u32 y = 0; y < 5; ++y) {
        for (u32 x = 0; x < 5; ++x) {
            const bool edgeX = x == 0 || x == 4;
            const bool edgeY = y == 0 || y == 4;
            const std::array<u8, 3> color = edgeX && edgeY   ? std::array<u8, 3>{255, 60, 60}
                                            : edgeX || edgeY ? std::array<u8, 3>{60, 220, 60}
                                                             : std::array<u8, 3>{40, 40, 200};
            for (u32 c = 0; c < 4; ++c) {
                texels[(((y * 5) + x) * 4) + c] = static_cast<std::byte>(c < 3 ? color[c] : 255);
            }
        }
    }
    const auto panel = app.assets().load<renderer::Texture>(
        "snapshot://ui-panel", [&] { return renderer::Texture::create(snapshot.device(), {5, 5}, texels); });
    const std::array<std::byte, 4> one{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    const auto white = app.assets().load<renderer::Texture>(
        "snapshot://ui-white-bar", [&] { return renderer::Texture::create(snapshot.device(), {1, 1}, one); });
    level.world().resource<scene::UiScreen>() = {.outputSize = kSnapshotSize, .windowSize = kSnapshotSize};
    level.world().resource<scene::UiSettings>() = {.referenceHeight = 90.0F};
    const auto slice = [&](Vec2 position, Vec2 size) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::UiRect>(entity, scene::UiRect::anchored({0.0F, 0.0F}, position, size));
        level.add<scene::SpriteRenderer>(entity, scene::SpriteRenderer{.texture = panel});
        level.add<scene::UiNineSlice>(entity,
                                      scene::UiNineSlice{.border = Vec4{1.0F}, .unitsPerTexel = 6.0F});
    };
    slice({6.0F, 50.0F}, {24.0F, 30.0F});
    slice({40.0F, 40.0F}, {110.0F, 40.0F});
    const ecs::Entity bar = level.spawn();
    level.add<scene::UiRect>(bar, scene::UiRect::anchored({0.0F, 0.0F}, {10.0F, 10.0F}, {100.0F, 10.0F}));
    level.add<scene::SpriteRenderer>(
        bar, scene::SpriteRenderer{.texture = white, .tint = {.r = 0.1F, .g = 0.1F, .b = 0.1F, .a = 1.0F}});
    level.add<scene::UiProgressBar>(bar, scene::UiProgressBar{.value = 0.4F, .trail = 0.7F});
    level.run(ecs::Phase::PostUpdate);
    level.run(ecs::Phase::PostUpdate);
    level.world().get<scene::UiProgressBar>(bar).trail = 0.7F;
    auto& extraction = level.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kSnapshotSize;
    level.run(ecs::Phase::Extract);
    extraction.packet.views.push_back(view(10.0F, {.r = 0.02F, .g = 0.02F, .b = 0.05F, .a = 1.0F}));

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        app.renderer().render(extraction.packet, snapshot.output(), commands);
    });
    checkSnapshot("ui_widgets", image);
}

TEST_CASE("Snapshot: physics debug drawing of shapes, contacts, a joint and centers of mass",
          "[snapshot][gpu][physics]") {
    if (!renderer::kDebugDrawCompiled) {
        SKIP("debug draw is compiled out");
    }
    SnapshotRenderer snapshot;
    engine::App& app = snapshot.app();
    scene::Scene level("physics");
    const ecs::Entity camera = level.spawn();
    // Half a pixel aside, so that level lines go through the middle of pixels and not between two rows, where
    // rasterizers choose differently.
    level.add<scene::Transform>(camera, scene::Transform{.position = {0.05F, 0.05F, 0.0F}});
    level.add<scene::Camera>(camera,
                             scene::Camera{.projection = scene::Orthographic{.height = 9.0F},
                                           .clearColor = {.r = 0.02F, .g = 0.02F, .b = 0.03F, .a = 1.0F}});
    const auto body = [&](Vec2 position, const scene::RigidBody2D& settings,
                          const scene::Collider2D& collider) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::Transform>(entity, scene::Transform{.position = {position, 0.0F}});
        level.add<scene::RigidBody2D>(entity, settings);
        level.add<scene::Collider2D>(entity, collider);
        return entity;
    };
    using physics::BodyType;
    body({0.0F, -3.5F}, {.type = BodyType::Static}, {.size = {14.0F, 1.0F}});
    body({-5.0F, -2.5F}, {}, {});
    body({-5.0F, -1.5F}, {}, {});
    body({-2.5F, -2.4F}, {}, {.shape = scene::ColliderShape::Circle, .size = {1.2F, 1.2F}});
    body({0.0F, -2.0F}, {.type = BodyType::Kinematic},
         {.shape = scene::ColliderShape::Capsule, .size = {1.0F, 2.0F}});
    // A lamp on a rod, at rest.
    const ecs::Entity hook = body({4.0F, 3.0F}, {.type = BodyType::Static}, {.size = {1.0F, 0.4F}});
    const ecs::Entity lamp = body({4.0F, 0.0F}, {}, {});
    level.add<scene::Joint2D>(lamp, scene::Joint2D{.other = hook, .length = 3.0F});

    auto& debug = level.world().resource<scene::PhysicsDebug>();
    debug.enabled = true;
    debug.massCenters = true;
    debug.pointSize = 0.3F;
    for (int frame = 0; frame < 10; ++frame) {
        level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
        level.run(ecs::Phase::FixedUpdate);
    }
    level.run(ecs::Phase::PostUpdate);
    auto& extraction = level.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kSnapshotSize;
    level.run(ecs::Phase::Extract);
    REQUIRE_FALSE(extraction.packet.debugLines.empty());

    const Image image = snapshot.render([&](rhi::CommandList& commands) {
        app.renderer().render(extraction.packet, snapshot.output(), commands);
    });
    // Rasterizers place slanted lines a pixel apart.
    checkSnapshot("physics_debug", image, {.channel = 6, .maxDifferingRatio = 0.03});
}
