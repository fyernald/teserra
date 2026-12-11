// The sprite batcher's CPU work per frame (#138): sorting and batching 10 000 sprites with 16 textures, and
// expanding them into four vertices each, the part instanced sprites would replace. CPU only, no GPU or
// window. Run the Release build: `teserra_sprite_bench "[sprites]"`.

#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/sprite_batcher.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;

namespace {

constexpr usize kSprites = 10'000;
constexpr u32 kTextures = 16;

// The scene of examples/sprite_stress: discs of random size, rotation and color over a wide field, a texture
// each from 16, two layers.
std::vector<SpriteDrawItem> stressSprites() {
    std::mt19937 random(138); // NOLINT(bugprone-random-generator-seed): the same scene on every run
    std::uniform_real_distribution<f32> position(-500.0F, 500.0F);
    std::uniform_real_distribution<f32> angle(0.0F, 6.2831853F);
    std::uniform_real_distribution<f32> unit(0.0F, 1.0F);
    std::vector<SpriteDrawItem> sprites(kSprites);
    for (usize i = 0; i < kSprites; ++i) {
        SpriteDrawItem& sprite = sprites[i];
        const f32 radians = angle(random);
        const f32 cosine = std::cos(radians);
        const f32 sine = std::sin(radians);
        sprite.world = Mat4(1.0F);
        sprite.world[0] = Vec4(cosine, sine, 0.0F, 0.0F);
        sprite.world[1] = Vec4(-sine, cosine, 0.0F, 0.0F);
        sprite.world[3] = Vec4(position(random), position(random), 0.0F, 1.0F);
        sprite.size = Vec2(4.0F + (12.0F * unit(random)));
        sprite.tint = Color{.r = unit(random), .g = unit(random), .b = unit(random), .a = 1.0F};
        sprite.texture = rhi::TextureHandle{static_cast<u32>(1 + (i % kTextures)), 1};
        sprite.layer = static_cast<i16>(i % 2);
        sprite.sortDepth = -sprite.world[3].y;
        sprite.emissive = i % 10 == 0; // bolts and glows over a lit scene
    }
    return sprites;
}

} // namespace

TEST_CASE("Sprite batcher: 10 000 sprites, 16 textures", "[renderer][sprites][!benchmark]") {
    const std::vector<SpriteDrawItem> sprites = stressSprites();
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    std::vector<std::byte> vertices(batcher.vertexBytes());
    batcher.writeVertices(sprites, vertices);
    REQUIRE(batcher.order().size() == kSprites);

    BENCHMARK("prepare: sort and batch") {
        batcher.prepare(sprites);
        return batcher.batches().size();
    };
    BENCHMARK("writeVertices: four vertices per sprite") {
        batcher.writeVertices(sprites, vertices);
        return vertices[0];
    };
    BENCHMARK("prepare, emissive last (lit scene)") {
        batcher.prepare(sprites, true);
        return batcher.batches().size();
    };
    BENCHMARK("prepare and writeVertices") {
        batcher.prepare(sprites);
        batcher.writeVertices(sprites, vertices);
        return vertices[0];
    };
}
