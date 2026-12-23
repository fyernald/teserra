// The sprite pass on the null backend: 10 000 sprites over 16 textures take one draw per texture, with the
// pipeline bound once and the material group bound per texture; blend changes switch pipelines; every view
// sets its area and camera; views render into their camera's target with depth; GPU particle pools are
// stepped before the render pass and drawn by layer; and a steady-state frame creates nothing and allocates
// nothing.

#include <teserra/renderer/sprite_pass.hpp>

#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/backend/commands.hpp>
#include <teserra/rhi/buffer.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;

namespace {

struct Scene {
    explicit Scene(u32 textureCount) {
        renderer = *Renderer::create(*device);
        auto created = SpritePass::create(*device, renderer->frameGroupLayout());
        REQUIRE(created.has_value());
        sprites = created->get();
        renderer->addPass(std::move(created).value());
        target = {.texture = *device->createTexture({.format = rhi::Format::Rgba8Srgb,
                                                     .width = 320,
                                                     .height = 200,
                                                     .usage = rhi::TextureUsage::RenderTarget}),
                  .format = rhi::Format::Rgba8Srgb,
                  .size = {320, 200}};
        for (u32 i = 0; i < textureCount; ++i) {
            textures.push_back(*device->createTexture({.width = 16, .height = 16}));
        }
        packet.views.push_back({});
    }
    ~Scene() {
        renderer.reset();
        for (const rhi::TextureHandle texture : textures) {
            device->destroy(texture);
        }
        device->destroy(target.texture);
    }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    Scene(Scene&&) = delete;
    Scene& operator=(Scene&&) = delete;

    // Renders one frame; returns the sprite pass's commands (not the renderer's composite pass after it), one
    // per line without the nesting indentation.
    std::vector<std::string> render() {
        device->beginFrame();
        rhi::CommandList& commands = device->acquireCommandList();
        renderer->render(packet, target, commands);
        device->submit(commands);
        std::istringstream stream(rhi::describeCommands(*device->submitted()[0]));
        device->endFrame();
        std::vector<std::string> lines;
        for (std::string line; std::getline(stream, line);) {
            line = line.substr(line.find_first_not_of(' '));
            if (line == R"(PushDebugGroup "Composite")") {
                break;
            }
            lines.push_back(line);
        }
        return lines;
    }

    std::unique_ptr<rhi::null::NullDevice> device =
        rhi::null::createHeadlessDevice({.enableValidation = true});
    std::unique_ptr<Renderer> renderer;
    SpritePass* sprites = nullptr;
    FrameTarget target;
    std::vector<rhi::TextureHandle> textures;
    FramePacket packet;
};

std::vector<std::string> linesStartingWith(const std::vector<std::string>& lines, std::string_view prefix) {
    std::vector<std::string> kept;
    std::ranges::copy_if(lines, std::back_inserter(kept),
                         [&](const std::string& line) { return line.starts_with(prefix); });
    return kept;
}

usize countStartingWith(const std::vector<std::string>& lines, std::string_view prefix) {
    return linesStartingWith(lines, prefix).size();
}

} // namespace

TEST_CASE("Sprite pass: 10 000 sprites over 16 textures take one draw per texture", "[renderer][sprites]") {
    Scene scene(16);
    scene.packet.sprites.reserve(10'000);
    for (u32 i = 0; i < 10'000; ++i) {
        scene.packet.sprites.push_back({.texture = scene.textures[(i * 7) % 16]});
    }

    const std::vector<std::string> lines = scene.render();

    CHECK(countStartingWith(lines, "DrawIndexed") == 16); // the acceptance limit is 20
    CHECK(countStartingWith(lines, "BindPipeline") == 1);
    CHECK(countStartingWith(lines, "BindGroup index=2") == 16);
    CHECK(countStartingWith(lines, "BindGroup index=0") == 1); // the view's camera
    CHECK(scene.sprites->stats().sprites == 10'000);
    CHECK(scene.sprites->stats().batches == 16);
    CHECK(scene.sprites->stats().drawCalls == 16);
    // Each draw covers its batch's quads from its first vertex: 625 sprites per texture.
    const std::vector<std::string> draws = linesStartingWith(lines, "DrawIndexed");
    REQUIRE(draws.size() == 16);
    CHECK(draws[0] ==
          "DrawIndexed indexCount=3750 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0");
    CHECK(draws[1] ==
          "DrawIndexed indexCount=3750 instanceCount=1 firstIndex=0 vertexOffset=2500 firstInstance=0");
}

TEST_CASE("Sprite pass: a blend change switches the pipeline", "[renderer][sprites]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}, {.texture = scene.textures[0]}};
    scene.packet.sprites[1].blend = SpriteBlend::Additive;

    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "DrawIndexed") == 2);
    CHECK(countStartingWith(lines, "BindPipeline") == 2);
    CHECK(countStartingWith(lines, "BindGroup index=2") == 1); // the same texture stays bound
}

TEST_CASE("Sprite pass: every view sets its area and camera", "[renderer][sprites]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.views = {
        RenderView{.viewport = {.position = {0.0F, 0.0F}, .size = {0.5F, 1.0F}}},
        RenderView{.order = 1, .viewport = {.position = {0.5F, 0.0F}, .size = {0.5F, 1.0F}}}};

    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "DrawIndexed") == 2);
    CHECK(countStartingWith(lines, "BindGroup index=0") == 2);
    CHECK(linesStartingWith(lines, "SetScissor") ==
          std::vector<std::string>{"SetScissor x=0 y=0 width=160 height=200",
                                   "SetScissor x=160 y=0 width=160 height=200"});
}

TEST_CASE("Sprite pass: no sprites still clears the target", "[renderer][sprites]") {
    Scene scene(0);
    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "BeginRenderPass") == 1);
    CHECK(countStartingWith(lines, "DrawIndexed") == 0);
}

TEST_CASE("Sprite pass: steady-state frames create nothing and allocate nothing",
          "[renderer][sprites][allocation]") {
    Scene scene(16);
    for (u32 i = 0; i < 1000; ++i) {
        scene.packet.sprites.push_back({.texture = scene.textures[i % 16]});
    }
    // Meshes between them, uploaded every frame.
    for (u32 i = 0; i < 16; ++i) {
        const auto first = static_cast<u32>(scene.packet.meshVertices.size());
        scene.packet.meshVertices.resize(first + 4);
        scene.packet.meshes.push_back({.firstVertex = first,
                                       .vertexCount = 4,
                                       .firstIndex = 0,
                                       .indexCount = 6,
                                       .texture = scene.textures[i],
                                       .sortDepth = static_cast<f32>(i)});
    }
    scene.packet.meshIndices = {0, 1, 2, 0, 2, 3};
    const auto frame = [&] {
        scene.device->beginFrame();
        rhi::CommandList& commands = scene.device->acquireCommandList();
        scene.renderer->render(scene.packet, scene.target, commands);
        scene.device->submit(commands);
        scene.device->endFrame();
    };
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        frame();
    }
    const usize objects = scene.device->liveObjectCount();

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        frame();
        frame();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.device->liveObjectCount() == objects);
}

namespace {

// The index of the first line that is `wanted`, or the number of lines.
usize lineOf(const std::vector<std::string>& lines, std::string_view wanted) {
    return static_cast<usize>(std::distance(lines.begin(), std::ranges::find(lines, wanted)));
}

} // namespace

TEST_CASE("2D lighting: white ambient without lights draws as without lighting", "[renderer][lights]") {
    // Two scenes alike, each rendering its first frame, so their commands compare line by line.
    Scene plain(2);
    plain.packet.sprites = {{.texture = plain.textures[0]}, {.texture = plain.textures[1], .layer = 1}};
    const std::vector<std::string> unlit = plain.render();

    // Emissive sprites change nothing while the frame is not lit, not even the order.
    Scene scene(2);
    scene.packet.sprites = {{.texture = scene.textures[0], .emissive = true},
                            {.texture = scene.textures[1], .layer = 1}};
    CHECK_FALSE(scene.packet.lit());
    const std::vector<std::string> lines = scene.render();

    CHECK(lines == unlit);
    CHECK(countStartingWith(lines, R"(PushDebugGroup "Light)") == 0);
    CHECK(countStartingWith(lines, "BeginRenderPass") == 1);
    CHECK(scene.sprites->stats().lights == 0);
}

TEST_CASE("2D lighting: lights fill a buffer, which is applied before the emissive sprites",
          "[renderer][lights]") {
    Scene scene(2);
    // The emissive sprite is on the lower layer: it still draws after the lights.
    scene.packet.sprites = {{.texture = scene.textures[0], .emissive = true},
                            {.texture = scene.textures[1], .layer = 5}};
    scene.packet.lights = {{.radius = 2.0F}, {.position = {1.0F, 0.0F, 0.0F}, .radius = 3.0F}};

    const std::vector<std::string> lines = scene.render();

    // The light buffer's pass, then the scene's.
    CHECK(countStartingWith(lines, "BeginRenderPass") == 2);
    CHECK(countStartingWith(lines, "Draw vertexCount=6 instanceCount=2") == 1);
    CHECK(scene.sprites->stats().lights == 2);

    const std::vector<std::string> draws = linesStartingWith(lines, "Draw");
    REQUIRE(draws.size() == 4);
    CHECK(draws[0].starts_with("Draw vertexCount=6"));           // the lights, into their buffer
    CHECK(draws[1].ends_with("vertexOffset=0 firstInstance=0")); // the lit sprite, sorted first
    CHECK(draws[2].starts_with("Draw vertexCount=3"));           // the buffer over the view
    CHECK(draws[3].ends_with("vertexOffset=4 firstInstance=0")); // the emissive sprite
    CHECK(lineOf(lines, R"(PushDebugGroup "Lights")") < lineOf(lines, R"(PushDebugGroup "Light apply")"));
    // Applying the lights binds its own pipeline: the sprites' is bound again after it.
    CHECK(countStartingWith(lines, "BindPipeline") == 4);
}

TEST_CASE("2D lighting: lights with shadows draw their triangles after the whole squares",
          "[renderer][lights][shadows]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.lights = {{.radius = 2.0F}};
    // Two lights with shadows: a fan of two triangles, and one of a single triangle.
    scene.packet.lightAreaVertices = {{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 1.0F},
                                      {0.0F, 1.0F}, {5.0F, 0.0F}, {6.0F, 0.0F}, {6.0F, 1.0F}};
    scene.packet.lightAreas = {
        {.light = {.radius = 3.0F}, .firstVertex = 0, .vertexCount = 6},
        {.light = {.radius = 1.0F}, .firstVertex = 6, .vertexCount = 3},
        {.light = {.radius = 1.0F}, .firstVertex = 9, .vertexCount = 3}}; // past the end

    const std::vector<std::string> lines = scene.render();
    CHECK(scene.sprites->stats().lights == 4);
    const std::vector<std::string> draws = linesStartingWith(lines, "Draw");
    REQUIRE(draws.size() == 5);
    CHECK(draws[0] == "Draw vertexCount=6 instanceCount=1 firstVertex=0 firstInstance=0"); // the square
    // Each area is its own light, after the squares among the instances.
    CHECK(draws[1] == "Draw vertexCount=6 instanceCount=1 firstVertex=0 firstInstance=1");
    CHECK(draws[2] == "Draw vertexCount=3 instanceCount=1 firstVertex=6 firstInstance=2");
    CHECK(draws[3].ends_with("vertexOffset=0 firstInstance=0")); // the sprite
    CHECK(draws[4].starts_with("Draw vertexCount=3"));           // the buffer over the view

    // Only lights with shadows: no squares are drawn, and the frame is still lit.
    scene.packet.lights.clear();
    const std::vector<std::string> areasOnly = linesStartingWith(scene.render(), "Draw");
    REQUIRE(areasOnly.size() == 4);
    CHECK(areasOnly[0] == "Draw vertexCount=6 instanceCount=1 firstVertex=0 firstInstance=0");
    CHECK(areasOnly[1] == "Draw vertexCount=3 instanceCount=1 firstVertex=6 firstInstance=1");
}

TEST_CASE("2D lighting: a frame with normal maps draws its lit sprites into a normal buffer first",
          "[renderer][lights][normals]") {
    Scene scene(3);
    // A normal-mapped sprite, a flat one over it and an emissive one, which is not lit.
    scene.packet.sprites = {{.texture = scene.textures[0], .normalMap = scene.textures[1]},
                            {.texture = scene.textures[0], .layer = 1},
                            {.texture = scene.textures[2], .emissive = true}};
    scene.packet.lights = {{.radius = 2.0F}};

    const std::vector<std::string> lines = scene.render();
    // The normal buffer's pass, the light buffer's and the scene's.
    CHECK(countStartingWith(lines, "BeginRenderPass") == 3);
    CHECK(lineOf(lines, R"(PushDebugGroup "Normals")") < lineOf(lines, "Draw vertexCount=6 instanceCount=1"));
    const std::vector<std::string> draws = linesStartingWith(lines, "Draw");
    REQUIRE(draws.size() == 7); // 2 normal draws, the light, 2 lit sprites, the apply, the emissive sprite
    // The lit sprites in draw order, the normal-mapped one first; the emissive one is not among them.
    CHECK(draws[0] == "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0");
    CHECK(draws[1] == "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=4 firstInstance=0");
    CHECK(draws[2].starts_with("Draw vertexCount=6"));     // the light
    CHECK(countStartingWith(lines, "PushConstants") == 2); // whether each batch has a normal map

    // Without a normal map, the frame draws as before: no normal pass.
    scene.packet.sprites[0].normalMap = {};
    const std::vector<std::string> flat = scene.render();
    CHECK(countStartingWith(flat, "BeginRenderPass") == 2);
    CHECK(countStartingWith(flat, R"(PushDebugGroup "Normals")") == 0);
}

TEST_CASE("2D lighting: normal buffers create nothing and allocate nothing in steady frames",
          "[renderer][lights][normals][allocation]") {
    Scene scene(2);
    scene.packet.sprites = {{.texture = scene.textures[0], .normalMap = scene.textures[1]}};
    scene.packet.lights = {{.radius = 2.0F}};
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        (void)scene.render();
    }
    const usize objects = scene.device->liveObjectCount();
    const auto frame = [&] {
        scene.device->beginFrame();
        rhi::CommandList& commands = scene.device->acquireCommandList();
        scene.renderer->render(scene.packet, scene.target, commands);
        scene.device->submit(commands);
        scene.device->endFrame();
    };
    frame();
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        for (int i = 0; i < 10; ++i) {
            frame();
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.device->liveObjectCount() == objects);
}

TEST_CASE("2D lighting: a dark ambient darkens without any light", "[renderer][lights]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.ambient = {.r = 0.2F, .g = 0.2F, .b = 0.3F, .a = 1.0F};

    const std::vector<std::string> lines = scene.render();

    CHECK(countStartingWith(lines, "BeginRenderPass") == 2);
    CHECK(countStartingWith(lines, "Draw vertexCount=6") == 0);
    CHECK(countStartingWith(lines, "Draw vertexCount=3") == 1);
}

TEST_CASE("2D lighting: camera render targets are not lit", "[renderer][lights]") {
    Scene scene(1);
    const Result<RenderTargetHandle> minimap = scene.renderer->createRenderTarget({.size = {64U, 64U}});
    REQUIRE(minimap.has_value());
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.lights = {{.radius = 2.0F}};
    scene.packet.views = {RenderView{.target = *minimap}, RenderView{.order = 1}};

    const std::vector<std::string> lines = scene.render();

    // One light buffer (the scene view's), the minimap's pass and the scene's.
    CHECK(countStartingWith(lines, "BeginRenderPass") == 3);
    CHECK(countStartingWith(lines, "Draw vertexCount=6") == 1);
    CHECK(countStartingWith(lines, "Draw vertexCount=3") == 1);
    scene.renderer->destroyRenderTarget(*minimap);
}

TEST_CASE("2D lighting: steady-state lit frames create nothing and allocate nothing",
          "[renderer][lights][allocation]") {
    Scene scene(4);
    for (u32 i = 0; i < 100; ++i) {
        scene.packet.sprites.push_back({.texture = scene.textures[i % 4], .emissive = i % 3 == 0});
        scene.packet.lights.push_back({.radius = 1.0F});
    }
    const auto frame = [&] {
        scene.device->beginFrame();
        rhi::CommandList& commands = scene.device->acquireCommandList();
        scene.renderer->render(scene.packet, scene.target, commands);
        scene.device->submit(commands);
        scene.device->endFrame();
    };
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        frame();
    }
    const usize objects = scene.device->liveObjectCount();

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        frame();
        frame();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.device->liveObjectCount() == objects);

    // A new light buffer size replaces the buffer.
    scene.packet.lightScale = 0.25F;
    frame();
    CHECK(scene.device->liveObjectCount() == objects);
}

TEST_CASE("Sprite pass: forgetTexture destroys the texture's bind group", "[renderer][sprites]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    static_cast<void>(scene.render());
    const usize withGroup = scene.device->liveObjectCount();

    scene.sprites->forgetTexture(scene.textures[0]);
    CHECK(scene.device->liveObjectCount() == withGroup - 1);
    scene.sprites->forgetTexture(scene.textures[0]); // nothing left to forget
    CHECK(scene.device->liveObjectCount() == withGroup - 1);
}

TEST_CASE("Sprite pass: tilemap chunks draw before the sprites of their layer",
          "[renderer][sprites][tilemap]") {
    Scene scene(2);
    const rhi::TextureHandle tiles = scene.textures[0];
    const rhi::TextureHandle hero = scene.textures[1];
    std::vector<rhi::BufferHandle> buffers;
    buffers.reserve(3);
    for (int i = 0; i < 3; ++i) {
        buffers.push_back(*scene.device->createBuffer(
            {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst}));
    }
    // Chunks given out of layer order; one has no quads and is skipped.
    scene.packet.tilemapChunks = {
        {.vertexBuffer = buffers[0], .quadCount = 3, .texture = tiles, .layer = 2},
        {.vertexBuffer = buffers[1], .quadCount = 5, .texture = tiles, .layer = 0},
        {.vertexBuffer = buffers[2], .quadCount = 0, .texture = tiles, .layer = 1},
    };
    // Sprites on layers 0, 1 and 3, all of one texture: one batch that the chunk of layer 2 splits.
    scene.packet.sprites = {
        {.texture = hero, .layer = 0}, {.texture = hero, .layer = 1}, {.texture = hero, .layer = 3}};

    const std::vector<std::string> draws = linesStartingWith(scene.render(), "DrawIndexed");
    // Layer 0 chunk, sprites of layers 0 and 1, layer 2 chunk, sprite of layer 3.
    CHECK(draws ==
          std::vector<std::string>{
              "DrawIndexed indexCount=30 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=12 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=18 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=8 firstInstance=0",
          });
    CHECK(scene.sprites->stats().tilemapChunks == 2);
    CHECK(scene.sprites->stats().batches == 1);
    CHECK(scene.sprites->stats().drawCalls == 4);
    for (const rhi::BufferHandle buffer : buffers) {
        scene.device->destroy(buffer);
    }
}

TEST_CASE("Sprite pass: chunks with a depth draw among the sprites of their layer",
          "[renderer][sprites][tilemap]") {
    Scene scene(2);
    const rhi::TextureHandle tiles = scene.textures[0];
    const rhi::TextureHandle hero = scene.textures[1];
    const rhi::BufferHandle ground = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    const rhi::BufferHandle trees = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    // Two rows of a y-sorted layer, given lower row first, and a ground chunk without a depth.
    scene.packet.tilemapChunks = {
        {.vertexBuffer = trees, .firstQuad = 2, .quadCount = 1, .texture = tiles, .sortDepth = -1.0F},
        {.vertexBuffer = trees, .firstQuad = 0, .quadCount = 2, .texture = tiles, .sortDepth = -3.0F},
        {.vertexBuffer = ground, .quadCount = 1, .texture = tiles},
    };
    // A sprite between the rows, and one below both.
    scene.packet.sprites = {{.texture = hero, .sortDepth = 0.0F}, {.texture = hero, .sortDepth = -2.0F}};

    // The ground, the upper row, the sprite between the rows, the lower row, the sprite below it.
    CHECK(linesStartingWith(scene.render(), "DrawIndexed") ==
          std::vector<std::string>{
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=12 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=12 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=4 firstInstance=0",
          });
    CHECK(scene.sprites->stats().tilemapChunks == 3);
    scene.device->destroy(ground);
    scene.device->destroy(trees);
}

TEST_CASE("Sprite pass: tilemap chunks draw without sprites, with their own sampler",
          "[renderer][sprites][tilemap]") {
    Scene scene(1);
    const rhi::BufferHandle buffer = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    scene.packet.tilemapChunks = {{.vertexBuffer = buffer, .quadCount = 1, .texture = scene.textures[0]},
                                  {.vertexBuffer = buffer, .quadCount = 2, .texture = scene.textures[0]}};
    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "DrawIndexed") == 2);
    CHECK(countStartingWith(lines, "BindVertexBuffer") == 1); // the same buffer stays bound
    CHECK(countStartingWith(lines, "BindGroup index=2") == 1);
    const usize objects = scene.device->liveObjectCount();

    // The same texture on a sprite gets a second group, with the sprite sampler.
    scene.packet.sprites = {{.texture = scene.textures[0], .layer = 5}};
    const std::vector<std::string> mixed = scene.render();
    CHECK(countStartingWith(mixed, "BindGroup index=2") == 2);
    CHECK(scene.device->liveObjectCount() == objects + 1);
    scene.sprites->forgetTexture(scene.textures[0]); // both groups
    CHECK(scene.device->liveObjectCount() == objects - 1);
    scene.device->destroy(buffer);
}

TEST_CASE("Sprite pass: the scene target has a depth attachment, cleared with the color",
          "[renderer][sprites][targets]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    const std::vector<std::string> passes = linesStartingWith(scene.render(), "BeginRenderPass");
    REQUIRE(passes.size() == 1);
    CHECK(passes[0].find("load=Clear store=Store clear=(0, 0, 0, 1) depth=") != std::string::npos);
    CHECK(passes[0].ends_with("load=Clear store=Store clear=1"));
}

TEST_CASE("Sprite pass: views render into their camera's target, each target cleared once",
          "[renderer][sprites][targets]") {
    Scene scene(1);
    const RenderTargetHandle minimap =
        *scene.renderer->createRenderTarget({.size = {64, 48}, .debugName = "Map"});
    const rhi::TextureHandle minimapColor = scene.renderer->renderTarget(minimap)->texture;
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.views = {
        RenderView{.order = 1},
        RenderView{.clearColor = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}, .order = 0, .target = minimap},
        RenderView{.order = 2, .viewport = {.position = {0.5F, 0.0F}, .size = {0.5F, 0.5F}}},
    };

    const std::vector<std::string> lines = scene.render();
    const std::vector<std::string> passes = linesStartingWith(lines, "BeginRenderPass");
    // The minimap first (order 0), then both scene views in one pass.
    REQUIRE(passes.size() == 2);
    CHECK(passes[0].starts_with(
        std::format("BeginRenderPass color0={} load=Clear store=Store clear=(1, 0, 0, 1)", minimapColor)));
    CHECK(passes[1].find("load=Clear") != std::string::npos);
    CHECK(linesStartingWith(lines, "SetScissor") ==
          std::vector<std::string>{"SetScissor x=0 y=0 width=64 height=48",
                                   "SetScissor x=0 y=0 width=320 height=200",
                                   "SetScissor x=160 y=0 width=160 height=100"});
    CHECK(countStartingWith(lines, "DrawIndexed") == 3);
    scene.renderer->destroyRenderTarget(minimap);
}

TEST_CASE("Sprite pass: the scene target is cleared when every view has its own target",
          "[renderer][sprites][targets]") {
    Scene scene(0);
    const RenderTargetHandle minimap = *scene.renderer->createRenderTarget({.size = {32, 32}});
    scene.packet.views = {RenderView{.target = minimap}};
    const std::vector<std::string> passes = linesStartingWith(scene.render(), "BeginRenderPass");
    REQUIRE(passes.size() == 2);
    CHECK(passes[0].starts_with(
        std::format("BeginRenderPass color0={}", scene.renderer->renderTarget(minimap)->texture)));
    CHECK(passes[1].find("load=Clear") != std::string::npos);
    scene.renderer->destroyRenderTarget(minimap);
}

TEST_CASE("Sprite pass: a sprite showing a target is not drawn into that target",
          "[renderer][sprites][targets]") {
    Scene scene(1);
    const RenderTargetHandle minimap = *scene.renderer->createRenderTarget({.size = {32, 32}});
    const rhi::TextureHandle minimapColor = scene.renderer->renderTarget(minimap)->texture;
    scene.packet.sprites = {{.texture = scene.textures[0]}, {.texture = minimapColor, .layer = 1}};
    scene.packet.views = {RenderView{.target = minimap}, RenderView{.order = 1}};

    const std::vector<std::string> lines = scene.render();
    // The minimap's view draws only the other sprite; the scene's view draws both.
    CHECK(countStartingWith(lines, "DrawIndexed") == 3);
    CHECK(scene.sprites->stats().drawCalls == 3);
    scene.sprites->forgetTexture(minimapColor);
    scene.renderer->destroyRenderTarget(minimap);
}

TEST_CASE("2D lighting: pixel-art lights draw their own way, and moving creates nothing",
          "[renderer][lights][allocation]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.lights = {{.radius = 1.0F}};
    const Camera camera{.projection = Orthographic{.height = 10.0F}};
    Mat4 world{1.0F};
    world[3] = Vec4{0.0F, 0.0F, 10.0F, 1.0F};
    scene.packet.views[0] = renderView(camera, world, {320, 200});
    scene.packet.lightPixelsPerUnit = 8.0F;

    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "BeginRenderPass") == 2);    // the light buffer's and the scene's
    CHECK(countStartingWith(lines, "Draw vertexCount=6") == 2); // the light, and the grid over the view
    CHECK(countStartingWith(lines, "Draw vertexCount=3") == 0);

    const auto frame = [&](f32 x) {
        world[3].x = x;
        scene.packet.views[0] = renderView(camera, world, {320, 200});
        scene.device->beginFrame();
        rhi::CommandList& commands = scene.device->acquireCommandList();
        scene.renderer->render(scene.packet, scene.target, commands);
        scene.device->submit(commands);
        scene.device->endFrame();
    };
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        frame(0.0F);
    }
    const usize objects = scene.device->liveObjectCount();
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        for (int i = 0; i < 20; ++i) {
            frame(static_cast<f32>(i) * 0.03F);
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.device->liveObjectCount() == objects);

    // Back to smooth lights and again: each switch replaces the buffer.
    scene.packet.lightPixelsPerUnit = 0.0F;
    frame(0.0F);
    scene.packet.lightPixelsPerUnit = 8.0F;
    frame(0.0F);
    CHECK(scene.device->liveObjectCount() >= objects);
}

namespace {

// Adds a mesh of `indices` (counting from its first vertex) over `vertexCount` vertices to `packet`.
void addMesh(FramePacket& packet, MeshDrawItem mesh, u32 vertexCount, std::span<const u32> indices) {
    mesh.firstVertex = static_cast<u32>(packet.meshVertices.size());
    mesh.vertexCount = vertexCount;
    mesh.firstIndex = static_cast<u32>(packet.meshIndices.size());
    mesh.indexCount = static_cast<u32>(indices.size());
    packet.meshVertices.resize(packet.meshVertices.size() + vertexCount);
    packet.meshIndices.insert(packet.meshIndices.end(), indices.begin(), indices.end());
    packet.meshes.push_back(mesh);
}

constexpr std::array<u32, 6> kQuad{0, 1, 2, 0, 2, 3};
constexpr std::array<u32, 3> kTriangle{0, 1, 2};

} // namespace

TEST_CASE("Sprite pass: meshes draw between the sprites by layer and depth", "[renderer][sprites][meshes]") {
    Scene scene(3);
    const rhi::TextureHandle hero = scene.textures[0];
    const rhi::TextureHandle body = scene.textures[1];
    const rhi::TextureHandle tiles = scene.textures[2];
    const rhi::BufferHandle chunkVertices = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    // Sprites of one texture: one batch that the meshes and the chunk split.
    scene.packet.sprites = {{.texture = hero, .layer = 0, .sortDepth = 0.0F},
                            {.texture = hero, .layer = 0, .sortDepth = 2.0F},
                            {.texture = hero, .layer = 1, .sortDepth = 0.0F}};
    scene.packet.tilemapChunks = {
        {.vertexBuffer = chunkVertices, .quadCount = 2, .texture = tiles, .layer = 1}};
    // Given out of order. The mesh at the second sprite's layer and depth draws before it; the one of layer
    // 1 after that layer's chunk; the one without triangles not at all.
    addMesh(scene.packet, {.texture = body, .layer = 1, .sortDepth = -5.0F}, 4, kQuad);
    addMesh(scene.packet, {.texture = body, .layer = 0, .sortDepth = 2.0F}, 3, kTriangle);
    addMesh(scene.packet, {.texture = body, .layer = 0, .sortDepth = 1.0F}, 4, kQuad);
    addMesh(scene.packet, {.texture = body, .layer = 0, .sortDepth = 1.5F}, 3, {});

    const std::vector<std::string> lines = scene.render();
    CHECK(linesStartingWith(lines, "DrawIndexed") ==
          std::vector<std::string>{
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=9 vertexOffset=7 firstInstance=0",
              "DrawIndexed indexCount=3 instanceCount=1 firstIndex=6 vertexOffset=4 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=4 firstInstance=0",
              "DrawIndexed indexCount=12 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=0 firstInstance=0",
              "DrawIndexed indexCount=6 instanceCount=1 firstIndex=0 vertexOffset=8 firstInstance=0",
          });
    // Meshes index 32-bit indices of their own; the quads 16-bit ones, bound again after a mesh.
    const std::vector<std::string> indexBuffers = linesStartingWith(lines, "BindIndexBuffer");
    REQUIRE(indexBuffers.size() == 5);
    for (usize bound = 0; bound < indexBuffers.size(); ++bound) {
        CHECK(indexBuffers[bound].find(bound % 2 == 0 ? "Uint16" : "Uint32") != std::string::npos);
    }
    CHECK(scene.sprites->stats().meshes == 3);
    CHECK(scene.sprites->stats().drawCalls == 7);
    scene.device->destroy(chunkVertices);
}

TEST_CASE("Sprite pass: meshes draw without sprites, from one upload of their vertices and indices",
          "[renderer][sprites][meshes]") {
    Scene scene(2);
    addMesh(scene.packet, {.texture = scene.textures[0]}, 4, kQuad);
    addMesh(scene.packet, {.texture = scene.textures[0], .sortDepth = 1.0F}, 3, kTriangle);
    addMesh(scene.packet, {.texture = scene.textures[1], .blend = SpriteBlend::Additive, .sortDepth = 3.0F},
            3, kTriangle);

    const std::vector<std::string> lines = scene.render();
    CHECK(countStartingWith(lines, "DrawIndexed") == 3);
    CHECK(countStartingWith(lines, "BindVertexBuffer") == 1);
    CHECK(countStartingWith(lines, "BindIndexBuffer") == 1);
    CHECK(countStartingWith(lines, "BindGroup index=2") == 2);
    CHECK(countStartingWith(lines, "BindPipeline") == 2); // alpha, then additive
    CHECK(scene.sprites->stats().meshes == 3);
    CHECK(scene.sprites->stats().drawCalls == 3);
}

TEST_CASE("Sprite pass: a mesh showing a target is not drawn into that target",
          "[renderer][meshes][targets]") {
    Scene scene(1);
    const RenderTargetHandle minimap = *scene.renderer->createRenderTarget({.size = {32, 32}});
    const rhi::TextureHandle minimapColor = scene.renderer->renderTarget(minimap)->texture;
    addMesh(scene.packet, {.texture = scene.textures[0]}, 3, kTriangle);
    addMesh(scene.packet, {.texture = minimapColor, .layer = 1}, 3, kTriangle);
    scene.packet.views = {RenderView{.target = minimap}, RenderView{.order = 1}};

    // The minimap's view draws only the other mesh; the scene's view draws both.
    CHECK(countStartingWith(scene.render(), "DrawIndexed") == 3);
    scene.sprites->forgetTexture(minimapColor);
    scene.renderer->destroyRenderTarget(minimap);
}

TEST_CASE("2D lighting: meshes are lit, drawn before the lights are applied", "[renderer][lights][meshes]") {
    Scene scene(2);
    scene.packet.sprites = {{.texture = scene.textures[0], .layer = 5, .emissive = true}};
    addMesh(scene.packet, {.texture = scene.textures[1], .layer = 9}, 4, kQuad);
    scene.packet.lights = {{.radius = 2.0F}};

    const std::vector<std::string> draws = linesStartingWith(scene.render(), "Draw");
    REQUIRE(draws.size() == 4);
    CHECK(draws[0].starts_with("Draw vertexCount=6"));                        // the light, into its buffer
    CHECK(draws[1].find("firstIndex=0 vertexOffset=0") != std::string::npos); // the mesh, though higher
    CHECK(draws[2].starts_with("Draw vertexCount=3"));                        // the buffer over the view
    CHECK(draws[3].starts_with("DrawIndexed indexCount=6"));                  // the emissive sprite
}

namespace {

// The lines that start with any of `prefixes`, in their order.
std::vector<std::string> linesStartingWithAny(const std::vector<std::string>& lines,
                                              std::initializer_list<std::string_view> prefixes) {
    std::vector<std::string> kept;
    std::ranges::copy_if(lines, std::back_inserter(kept), [&](const std::string& line) {
        return std::ranges::any_of(prefixes,
                                   [&](std::string_view prefix) { return line.starts_with(prefix); });
    });
    return kept;
}

} // namespace

TEST_CASE("GPU particles: a pool is stepped by three dispatches before the render pass and drawn indirectly",
          "[renderer][sprites][particles]") {
    Scene scene(1);
    std::unique_ptr<GpuParticlePool> pool = *GpuParticlePool::create(*scene.device, 1000);
    scene.packet.gpuParticles.push_back({.pool = pool.get(),
                                         .emission = {.spawnCount = 300, .deltaTime = 0.016F},
                                         .texture = scene.textures[0]});

    const std::vector<std::string> lines = scene.render();
    const std::vector<std::string> steps =
        linesStartingWithAny(lines, {"BeginComputePass", "Dispatch", "EndComputePass", "BeginRenderPass"});
    REQUIRE(steps.size() >= 6);
    CHECK(steps[0] == "BeginComputePass");
    CHECK(steps[1] == "Dispatch x=2 y=1 z=1"); // emit: 300 spawns, 256 a workgroup
    CHECK(steps[2] == "Dispatch x=4 y=1 z=1"); // update: the whole pool
    CHECK(steps[3] == "Dispatch x=1 y=1 z=1"); // arguments
    CHECK(steps[4] == "EndComputePass");
    CHECK(steps[5].starts_with("BeginRenderPass"));
    const std::vector<std::string> draws = linesStartingWith(lines, "DrawIndirect");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].ends_with("+16")); // the DrawArgs after the counts
    CHECK(scene.sprites->stats().gpuParticlePools == 1);
    CHECK(scene.sprites->stats().drawCalls == 1);
}

TEST_CASE("GPU particles: a pool is stepped once a frame, and spawns nothing without spawns",
          "[renderer][sprites][particles]") {
    Scene scene(1);
    std::unique_ptr<GpuParticlePool> pool = *GpuParticlePool::create(*scene.device, 256);
    // Two items of one pool (a second view of the same effect) and one without a pool.
    scene.packet.gpuParticles = {{.pool = pool.get(), .texture = scene.textures[0]},
                                 {.pool = pool.get(), .texture = scene.textures[0], .layer = 1},
                                 {.texture = scene.textures[0]}};

    const std::vector<std::string> lines = scene.render();
    CHECK(linesStartingWith(lines, "Dispatch") ==
          std::vector<std::string>{"Dispatch x=1 y=1 z=1", "Dispatch x=1 y=1 z=1"}); // update, arguments
    CHECK(countStartingWith(lines, "DrawIndirect") == 2);
    CHECK(scene.sprites->stats().gpuParticlePools == 1);
}

TEST_CASE("GPU particles: draw after the sprites, chunks and meshes of their layer",
          "[renderer][sprites][particles]") {
    Scene scene(2);
    std::unique_ptr<GpuParticlePool> low = *GpuParticlePool::create(*scene.device, 64);
    std::unique_ptr<GpuParticlePool> high = *GpuParticlePool::create(*scene.device, 64);
    const rhi::BufferHandle chunk = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    // Given out of layer order: the particles of layer 2 first.
    scene.packet.gpuParticles = {{.pool = high.get(), .texture = scene.textures[1], .layer = 2},
                                 {.pool = low.get(), .texture = scene.textures[1], .layer = 0}};
    scene.packet.tilemapChunks = {
        {.vertexBuffer = chunk, .quadCount = 2, .texture = scene.textures[0], .layer = 1}};
    scene.packet.sprites = {{.texture = scene.textures[0], .layer = 0},
                            {.texture = scene.textures[0], .layer = 3}};

    const std::vector<std::string> draws =
        linesStartingWithAny(scene.render(), {"DrawIndexed", "DrawIndirect"});
    REQUIRE(draws.size() == 5);
    CHECK(draws[0].starts_with("DrawIndexed indexCount=6 "));  // the sprite of layer 0
    CHECK(draws[1].starts_with("DrawIndirect"));               // the particles of layer 0
    CHECK(draws[2].starts_with("DrawIndexed indexCount=12 ")); // the chunk of layer 1
    CHECK(draws[3].starts_with("DrawIndirect"));               // the particles of layer 2
    CHECK(draws[4].starts_with("DrawIndexed indexCount=6 "));  // the sprite of layer 3
    scene.device->destroy(chunk);
}

TEST_CASE("GPU particles: steady-state frames create nothing and allocate nothing",
          "[renderer][sprites][particles][allocation]") {
    Scene scene(1);
    std::unique_ptr<GpuParticlePool> pool = *GpuParticlePool::create(*scene.device, 10'000);
    scene.packet.sprites.push_back({.texture = scene.textures[0]});
    scene.packet.gpuParticles.push_back({.pool = pool.get(),
                                         .emission = {.spawnCount = 100, .deltaTime = 0.016F},
                                         .texture = scene.textures[0]});
    const auto frame = [&] {
        scene.device->beginFrame();
        rhi::CommandList& commands = scene.device->acquireCommandList();
        scene.renderer->render(scene.packet, scene.target, commands);
        scene.device->submit(commands);
        scene.device->endFrame();
    };
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        frame();
    }
    const usize objects = scene.device->liveObjectCount();

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        frame();
        frame();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(scene.device->liveObjectCount() == objects);
}

TEST_CASE("Sprite pass: a view draws only what is on its render layers", "[renderer][sprites][layers]") {
    Scene scene(2);
    const rhi::TextureHandle hero = scene.textures[0];
    const rhi::TextureHandle tiles = scene.textures[1];
    const rhi::BufferHandle chunkVertices = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    // Two sprites of layer 0 (the default), one of layer 2, a chunk of layer 2 and a mesh of layer 1.
    scene.packet.sprites = {
        {.texture = hero}, {.texture = hero, .renderLayers = 0b100}, {.texture = hero, .sortDepth = 1.0F}};
    scene.packet.tilemapChunks = {
        {.vertexBuffer = chunkVertices, .quadCount = 2, .texture = tiles, .renderLayers = 0b100}};
    addMesh(scene.packet, {.texture = tiles, .renderLayers = 0b010, .sortDepth = 0.5F}, 4, kQuad);
    scene.packet.views = {RenderView{.layerMask = kAllRenderLayers},
                          RenderView{.order = 1, .layerMask = 0b100},
                          RenderView{.order = 2, .layerMask = 0b001}};

    const std::vector<std::string> lines = scene.render();

    // Every view binds its camera; what each draws: everything, then layer 2's sprite and chunk, then the
    // two sprites of layer 0, whose batches the layer 2 sprite splits.
    CHECK(countStartingWith(lines, "BindGroup index=0") == 3);
    CHECK(countStartingWith(lines, "DrawIndexed") == 5 + 2 + 2);
    CHECK(scene.sprites->stats().batches == 3);
    scene.device->destroy(chunkVertices);
}

TEST_CASE("2D lighting: a view's normal buffer has only the sprites on its render layers",
          "[renderer][lights][normals][layers]") {
    Scene scene(2);
    scene.packet.sprites = {
        {.texture = scene.textures[0], .normalMap = scene.textures[1]},
        {.texture = scene.textures[0], .normalMap = scene.textures[1], .renderLayers = 0b10}};
    scene.packet.lights = {{.radius = 2.0F}};
    scene.packet.views = {RenderView{.layerMask = 0b01}};

    const std::vector<std::string> lines = scene.render();

    // One push of the normal pass and one draw in each of the normal buffer and the scene.
    CHECK(countStartingWith(lines, R"(PushDebugGroup "Normals")") == 1);
    CHECK(countStartingWith(lines, "PushConstants") == 1);
    CHECK(countStartingWith(lines, "DrawIndexed") == 2);
}

TEST_CASE("Sprite pass: a view of no layers draws nothing but still clears", "[renderer][sprites][layers]") {
    Scene scene(1);
    scene.packet.sprites = {{.texture = scene.textures[0]}};
    scene.packet.views = {RenderView{.layerMask = 0}};

    const std::vector<std::string> lines = scene.render();

    CHECK(countStartingWith(lines, "DrawIndexed") == 0);
    CHECK(countStartingWith(lines, "BeginRenderPass") == 1);
}

namespace {

// The samplers of the groups the sprite pass bound at set 2 in the last frame, in order (the renderer's
// composite pass after it is left out).
std::vector<rhi::SamplerDesc> boundSamplers(const rhi::null::NullDevice& device) {
    std::vector<rhi::SamplerDesc> samplers;
    for (const rhi::backend::Command command : device.submitted()[0]->commands()) {
        if (command.type() == rhi::backend::CommandType::PushDebugGroup &&
            command.debugLabel() == "Composite") {
            break;
        }
        if (command.type() != rhi::backend::CommandType::BindGroup ||
            command.as<rhi::backend::BindGroupCommand>().index != rhi::kMaterialGroup) {
            continue;
        }
        const rhi::BindGroupDesc* group =
            device.bindGroup(command.as<rhi::backend::BindGroupCommand>().group);
        REQUIRE(group != nullptr);
        REQUIRE(group->entries.size() == 1);
        const rhi::SamplerDesc* sampler = device.sampler(group->entries[0].sampler);
        REQUIRE(sampler != nullptr);
        samplers.push_back(*sampler);
    }
    return samplers;
}

} // namespace

TEST_CASE("Sprite pass: a texture is sampled with its own filter and wrap, or the pass's",
          "[renderer][sprites][sampling]") {
    Scene scene(3);
    const rhi::BufferHandle buffer = *scene.device->createBuffer(
        {.sizeInBytes = 4096, .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    // A sprite of the pass's filter (linear), a rope that tiles, a mirrored one, and a chunk of the tilemap
    // filter (nearest); the last sprite shares the rope's sampler.
    const assets::TextureSampling rope{.filter = assets::TextureFilter::Nearest,
                                       .wrap = assets::TextureWrap::Repeat};
    scene.packet.sprites = {
        {.texture = scene.textures[0], .layer = 1},
        {.texture = scene.textures[1], .sampling = rope, .layer = 2},
        {.texture = scene.textures[2],
         .sampling = {.filter = assets::TextureFilter::Linear, .wrap = assets::TextureWrap::Mirror},
         .layer = 3},
        {.texture = scene.textures[0], .sampling = rope, .layer = 4}};
    scene.packet.tilemapChunks = {{.vertexBuffer = buffer, .quadCount = 1, .texture = scene.textures[0]}};

    (void)scene.render();

    const std::vector<rhi::SamplerDesc> samplers = boundSamplers(*scene.device);
    REQUIRE(samplers.size() == 5);
    CHECK(samplers[0].magFilter == rhi::Filter::Nearest); // the chunk, at layer 0
    CHECK(samplers[0].addressU == rhi::AddressMode::ClampToEdge);
    CHECK(samplers[1].magFilter == rhi::Filter::Linear);
    CHECK(samplers[1].addressU == rhi::AddressMode::ClampToEdge);
    CHECK(samplers[2].magFilter == rhi::Filter::Nearest);
    CHECK(samplers[2].minFilter == rhi::Filter::Nearest);
    CHECK(samplers[2].addressU == rhi::AddressMode::Repeat);
    CHECK(samplers[2].addressV == rhi::AddressMode::Repeat);
    CHECK(samplers[3].magFilter == rhi::Filter::Linear);
    CHECK(samplers[3].addressU == rhi::AddressMode::MirroredRepeat);
    CHECK(samplers[4].addressU == rhi::AddressMode::Repeat);

    // Every sampler and group is made once: the next frame creates nothing.
    const usize objects = scene.device->liveObjectCount();
    (void)scene.render();
    CHECK(scene.device->liveObjectCount() == objects);
    scene.device->destroy(buffer);
}
