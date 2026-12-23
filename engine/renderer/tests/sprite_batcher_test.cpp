// The sprite batcher's CPU side: sort keys order layers, then depth, then batch; sorted sprites make the
// fewest batches, which break at texture, blend and capacity changes; equal keys keep their order; vertices
// carry the full 3D transform, top-left UVs and the tint, as the full matrix product and std::lround would
// give them (#559); and a steady-state frame allocates nothing.

#include <teserra/renderer/sprite_batcher.hpp>

#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <random>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;

namespace {

rhi::TextureHandle texture(u32 index) {
    return rhi::TextureHandle{index, 1};
}

SpriteDrawItem sprite(rhi::TextureHandle texture, i16 layer = 0, f32 sortDepth = 0.0F) {
    return {.texture = texture, .layer = layer, .sortDepth = sortDepth};
}

std::vector<SpriteVertex> vertices(const SpriteBatcher& batcher, std::span<const SpriteDrawItem> sprites) {
    std::vector<std::byte> bytes(batcher.vertexBytes());
    batcher.writeVertices(sprites, bytes);
    std::vector<SpriteVertex> result(bytes.size() / sizeof(SpriteVertex));
    std::memcpy(result.data(), bytes.data(), bytes.size());
    return result;
}

bool near(const Vec3& actual, const Vec3& expected, f32 tolerance = 1.0e-5F) {
    return std::abs(actual.x - expected.x) < tolerance && std::abs(actual.y - expected.y) < tolerance &&
           std::abs(actual.z - expected.z) < tolerance;
}

} // namespace

TEST_CASE("Sprite sort keys order layers, then depth, then texture and blend", "[renderer][sprites]") {
    const auto key = [](const SpriteDrawItem& item) { return spriteSortKey(item); };

    CHECK(key(sprite(texture(9), -2)) < key(sprite(texture(0), -1))); // negative layers first
    CHECK(key(sprite(texture(9), -1)) < key(sprite(texture(0), 0)));
    CHECK(key(sprite(texture(9), 0, -3.5F)) < key(sprite(texture(0), 0, -1.0F))); // negative depths
    CHECK(key(sprite(texture(9), 0, -1.0F)) < key(sprite(texture(0), 0, 0.25F)));
    CHECK(key(sprite(texture(9), 0, 0.25F)) < key(sprite(texture(0), 0, 8.0F)));
    CHECK(key(sprite(texture(1))) < key(sprite(texture(2)))); // then the batch id
    SpriteDrawItem additive = sprite(texture(1));
    additive.blend = SpriteBlend::Additive;
    CHECK(key(sprite(texture(1))) != key(additive));
}

TEST_CASE("Draw order keys order layers, then depth, and lead the sprite sort keys", "[renderer][sprites]") {
    CHECK(drawOrderKey(-2, 5.0F) < drawOrderKey(-1, -5.0F));
    CHECK(drawOrderKey(0, -3.5F) < drawOrderKey(0, -1.0F));
    CHECK(drawOrderKey(0, 0.25F) < drawOrderKey(0, 8.0F));
    CHECK(drawOrderKey(0, 1.0F) == drawOrderKey(0, 1.0F));
    // The draw order key fills the low 40 bits; a sprite's sort key puts its batch id under it.
    CHECK(drawOrderKey(32767, 1.0e30F) >> 40U == 0);
    const SpriteDrawItem item = sprite(texture(7), 3, -2.0F);
    CHECK(spriteSortKey(item) >> 24U == drawOrderKey(3, -2.0F));
}

TEST_CASE("Sorted sprites make one batch per texture in a layer", "[renderer][sprites]") {
    // 1000 sprites over 16 textures, interleaved, in one layer: 16 batches, one per texture.
    std::vector<SpriteDrawItem> sprites;
    sprites.reserve(1000);
    for (u32 i = 0; i < 1000; ++i) {
        sprites.push_back(sprite(texture((i * 7) % 16)));
    }
    SpriteBatcher batcher;
    batcher.prepare(sprites);

    REQUIRE(batcher.batches().size() == 16);
    u32 next = 0;
    for (const SpriteBatch& batch : batcher.batches()) {
        CHECK(batch.firstSprite == next); // contiguous, in draw order
        next += batch.spriteCount;
        for (u32 i = batch.firstSprite; i < batch.firstSprite + batch.spriteCount; ++i) {
            CHECK(sprites[batcher.order()[i]].texture == batch.texture);
        }
    }
    CHECK(next == 1000);

    // Layers come first: two layers with the same two textures need four batches.
    const std::array layered{sprite(texture(1), 1), sprite(texture(2), 0), sprite(texture(1), 0),
                             sprite(texture(2), 1)};
    batcher.prepare(layered);
    CHECK(batcher.batches().size() == 4);
    CHECK(batcher.order()[0] == 2); // layer 0, texture 1
}

TEST_CASE("A batch breaks at its capacity and at a blend change", "[renderer][sprites]") {
    SpriteBatcher batcher(3);
    const std::vector<SpriteDrawItem> sprites(7, sprite(texture(4)));
    batcher.prepare(sprites);
    REQUIRE(batcher.batches().size() == 3);
    CHECK(batcher.batches()[0].spriteCount == 3);
    CHECK(batcher.batches()[1].spriteCount == 3);
    CHECK(batcher.batches()[2].spriteCount == 1);
    CHECK(batcher.batches()[2].firstSprite == 6);

    std::array blended{sprite(texture(4)), sprite(texture(4))};
    blended[1].blend = SpriteBlend::Premultiplied;
    SpriteBatcher unlimited;
    unlimited.prepare(blended);
    REQUIRE(unlimited.batches().size() == 2);
    CHECK(unlimited.batches()[1].blend == SpriteBlend::Premultiplied);
}

TEST_CASE("A batch breaks where the normal map changes", "[renderer][sprites][lights]") {
    std::array sprites{sprite(texture(4)), sprite(texture(4)), sprite(texture(4))};
    sprites[1].normalMap = texture(9);
    sprites[2].normalMap = texture(9);
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    REQUIRE(batcher.batches().size() == 2);
    CHECK(batcher.batches()[0].normalMap.isNull());
    CHECK(batcher.batches()[1].normalMap == texture(9));
    CHECK(batcher.batches()[1].spriteCount == 2);
}

TEST_CASE("A batch breaks where the render layers change", "[renderer][sprites][layers]") {
    std::array sprites{sprite(texture(4)), sprite(texture(4)), sprite(texture(4)), sprite(texture(4))};
    sprites[2].renderLayers = 0b10;
    SpriteBatcher batcher;

    batcher.prepare(sprites);

    REQUIRE(batcher.batches().size() == 3);
    CHECK(batcher.batches()[0].spriteCount == 2);
    CHECK(batcher.batches()[0].renderLayers == kDefaultRenderLayers);
    CHECK(batcher.batches()[1].renderLayers == 0b10);
    CHECK(batcher.batches()[2].renderLayers == kDefaultRenderLayers);
    CHECK(drawsLayers(kAllRenderLayers, 0b10));
    CHECK_FALSE(drawsLayers(0b01, 0b10));
}

TEST_CASE("A batch breaks where the sampling of its texture changes", "[renderer][sprites][sampling]") {
    std::array sprites{sprite(texture(4)), sprite(texture(4)), sprite(texture(4))};
    sprites[2].sampling.wrap = assets::TextureWrap::Repeat;
    SpriteBatcher batcher;

    batcher.prepare(sprites);

    REQUIRE(batcher.batches().size() == 2);
    CHECK(batcher.batches()[0].spriteCount == 2);
    CHECK(batcher.batches()[0].sampling == assets::TextureSampling{});
    CHECK(batcher.batches()[1].sampling.wrap == assets::TextureWrap::Repeat);
}

TEST_CASE("Sprites with equal keys keep their order", "[renderer][sprites]") {
    std::vector<SpriteDrawItem> sprites(50, sprite(texture(3)));
    for (usize i = 0; i < sprites.size(); ++i) {
        sprites[i].size = Vec2{static_cast<f32>(i)}; // tells them apart without changing the key
    }
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    for (u32 i = 0; i < sprites.size(); ++i) {
        CHECK(batcher.order()[i] == i);
    }
}

TEST_CASE("Sprite vertices: the world transform, top-left UVs and the tint", "[renderer][sprites]") {
    // A 2 x 1 sprite around its center, turned 90 degrees about Z and moved to (5, 0, 2).
    Mat4 world{1.0F};
    world[0] = Vec4{0.0F, 1.0F, 0.0F, 0.0F}; // x turns into +y
    world[1] = Vec4{-1.0F, 0.0F, 0.0F, 0.0F};
    world[3] = Vec4{5.0F, 0.0F, 2.0F, 1.0F};
    const std::array sprites{SpriteDrawItem{
        .world = world,
        .uv = {.min = {0.25F, 0.5F}, .max = {0.75F, 1.0F}},
        .size = {2.0F, 1.0F},
        .tint = {.r = 1.0F, .g = 0.5F, .b = 0.0F, .a = 0.25F},
        .texture = texture(1),
    }};
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    const std::vector<SpriteVertex> quad = vertices(batcher, sprites);

    REQUIRE(quad.size() == 4);
    // Local corners top-left (-1, 0.5), bottom-left (-1, -0.5), bottom-right (1, -0.5), top-right (1, 0.5),
    // turned (x, y) -> (-y, x) and moved; z is kept.
    CHECK(near(quad[0].position, {4.5F, -1.0F, 2.0F}));
    CHECK(near(quad[1].position, {5.5F, -1.0F, 2.0F}));
    CHECK(near(quad[2].position, {5.5F, 1.0F, 2.0F}));
    CHECK(near(quad[3].position, {4.5F, 1.0F, 2.0F}));
    CHECK(quad[0].uv == Vec2{0.25F, 0.5F}); // the region's top-left corner
    CHECK(quad[1].uv == Vec2{0.25F, 1.0F});
    CHECK(quad[2].uv == Vec2{0.75F, 1.0F});
    CHECK(quad[3].uv == Vec2{0.75F, 0.5F});
    for (const SpriteVertex& vertex : quad) {
        CHECK(vertex.color == std::array<u8, 4>{255, 128, 0, 64});
    }
}

TEST_CASE("Sprite vertices follow the pivot", "[renderer][sprites]") {
    const std::array sprites{SpriteDrawItem{.size = {4.0F, 2.0F}, .pivot = {0.0F, 1.0F}}}; // bottom-left
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    const std::vector<SpriteVertex> quad = vertices(batcher, sprites);
    REQUIRE(quad.size() == 4);
    CHECK(near(quad[0].position, {0.0F, 2.0F, 0.0F})); // top-left
    CHECK(near(quad[2].position, {4.0F, 0.0F, 0.0F})); // bottom-right
}

TEST_CASE("Sprite vertices equal the full matrix transform and rounded bytes", "[renderer][sprites]") {
    // The expansion computes corners from the sprite's axes and rounds bytes without std::lround (#559); it
    // must give what world * (x, y, 0, 1) and lround give, for any transform, including projective ones.
    std::mt19937 random(559); // NOLINT(bugprone-random-generator-seed): the same sprites on every run
    std::uniform_real_distribution<f32> value(-3.0F, 3.0F);
    std::uniform_real_distribution<f32> unit(0.0F, 1.0F);
    // A channel whose scaled value is a float just below a half, which rounds down.
    f32 belowHalf = 0.5F / 255.0F;
    while (belowHalf * 255.0F >= 0.5F) {
        belowHalf = std::nextafter(belowHalf, 0.0F);
    }
    std::vector<SpriteDrawItem> sprites(64);
    for (SpriteDrawItem& sprite : sprites) {
        for (int column = 0; column < 4; ++column) {
            sprite.world[column] = Vec4(value(random), value(random), value(random), value(random));
        }
        sprite.size = Vec2(value(random), value(random));
        sprite.pivot = Vec2(unit(random), unit(random));
        sprite.uv = {.min = {unit(random), unit(random)}, .max = {unit(random), unit(random)}};
        // Out of range, on the halves and in between.
        sprite.tint = {.r = value(random), .g = 0.5F / 255.0F, .b = 127.5F / 255.0F, .a = unit(random)};
        sprite.flash.g = belowHalf;
        sprite.flash.r = unit(random);
        sprite.flash.a = unit(random);
    }
    SpriteBatcher batcher;
    batcher.prepare(sprites);
    const std::vector<SpriteVertex> quads = vertices(batcher, sprites);
    REQUIRE(quads.size() == sprites.size() * 4);

    const auto rounded = [](f32 channel) {
        return static_cast<u8>(std::lround(std::clamp(channel, 0.0F, 1.0F) * 255.0F));
    };
    constexpr std::array<Vec2, 4> kCorners{Vec2{0.0F, 0.0F}, Vec2{0.0F, 1.0F}, Vec2{1.0F, 1.0F},
                                           Vec2{1.0F, 0.0F}};
    for (usize drawn = 0; drawn < sprites.size(); ++drawn) {
        const SpriteDrawItem& sprite = sprites[batcher.order()[drawn]];
        for (usize corner = 0; corner < 4; ++corner) {
            const SpriteVertex& vertex = quads[(drawn * 4) + corner];
            const Vec2 local{(kCorners[corner].x - sprite.pivot.x) * sprite.size.x,
                             (sprite.pivot.y - kCorners[corner].y) * sprite.size.y};
            const Vec3 expected(sprite.world * Vec4(local, 0.0F, 1.0F));
            CHECK(near(vertex.position, expected, 1.0e-4F));
            CHECK(vertex.uv == sprite.uv.min + (kCorners[corner] * (sprite.uv.max - sprite.uv.min)));
            CHECK(vertex.color == std::array<u8, 4>{rounded(sprite.tint.r), rounded(sprite.tint.g),
                                                    rounded(sprite.tint.b), rounded(sprite.tint.a)});
            CHECK(vertex.flash == std::array<u8, 4>{rounded(sprite.flash.r), rounded(sprite.flash.g),
                                                    rounded(sprite.flash.b), rounded(sprite.flash.a)});
        }
    }
}

TEST_CASE("With emissive last, emissive sprites come after every lit one", "[renderer][sprites]") {
    std::vector<SpriteDrawItem> sprites{sprite(texture(1), 0), sprite(texture(1), 5), sprite(texture(1), 1),
                                        sprite(texture(1), 2)};
    sprites[0].emissive = true;
    sprites[3].emissive = true;
    SpriteBatcher batcher;

    batcher.prepare(sprites, true);
    // The lit sprites by layer, then the emissive ones by layer, in their own batch.
    CHECK(std::vector<u32>(batcher.order().begin(), batcher.order().end()) == std::vector<u32>{2, 1, 0, 3});
    REQUIRE(batcher.batches().size() == 2);
    CHECK_FALSE(batcher.batches()[0].emissive);
    CHECK(batcher.batches()[1].emissive);
    CHECK(batcher.batches()[1].firstSprite == 2);

    // Without it, emissive changes nothing: the layers decide.
    batcher.prepare(sprites);
    CHECK(std::vector<u32>(batcher.order().begin(), batcher.order().end()) == std::vector<u32>{0, 2, 3, 1});
    REQUIRE(batcher.batches().size() == 1);
    CHECK_FALSE(batcher.batches()[0].emissive);
}

TEST_CASE("The draw order is a stable sort by key, emissive sprites last", "[renderer][sprites]") {
    // The batcher radix-sorts (#561); this compares it with a stable comparison sort on scenes whose keys
    // share some digits and differ in others, with many equal keys.
    std::mt19937 random(561); // NOLINT(bugprone-random-generator-seed): the same scenes on every run
    for (const usize count : {0U, 1U, 2U, 3U, 255U, 256U, 257U, 5000U}) {
        std::uniform_int_distribution<int> layer(-2, 2);
        std::uniform_int_distribution<int> depth(-20, 20);
        std::uniform_int_distribution<u32> slot(1, 40);
        std::uniform_int_distribution<int> coin(0, 3);
        std::vector<SpriteDrawItem> sprites(count);
        for (SpriteDrawItem& item : sprites) {
            item = sprite(texture(slot(random)), static_cast<i16>(layer(random)),
                          static_cast<f32>(depth(random)) * 0.25F);
            item.blend = coin(random) == 0 ? SpriteBlend::Additive : SpriteBlend::Alpha;
            item.emissive = coin(random) == 0;
        }
        for (const bool emissiveLast : {false, true}) {
            std::vector<u32> expected(count);
            for (u32 index = 0; index < count; ++index) {
                expected[index] = index;
            }
            std::ranges::stable_sort(expected, [&](u32 a, u32 b) {
                const bool lastA = emissiveLast && sprites[a].emissive;
                const bool lastB = emissiveLast && sprites[b].emissive;
                if (lastA != lastB) {
                    return lastB;
                }
                return spriteSortKey(sprites[a]) < spriteSortKey(sprites[b]);
            });
            SpriteBatcher batcher;
            batcher.prepare(sprites, emissiveLast);
            CAPTURE(count, emissiveLast);
            CHECK(std::ranges::equal(batcher.order(), expected));
        }
    }
}

TEST_CASE("Sprite batching allocates nothing in steady state", "[renderer][sprites][allocation]") {
    std::vector<SpriteDrawItem> sprites;
    sprites.reserve(10'000);
    for (u32 i = 0; i < 10'000; ++i) {
        sprites.push_back(sprite(texture(i % 16), static_cast<i16>(i % 3)));
        sprites.back().emissive = i % 5 == 0;
    }
    std::vector<std::byte> vertexMemory(sprites.size() * 4 * sizeof(SpriteVertex));
    SpriteBatcher batcher;
    batcher.prepare(sprites, true); // warm-up: the arrays grow once
    batcher.writeVertices(sprites, vertexMemory);

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        batcher.prepare(sprites, true); // the radix sort and the emissive partition reuse their buffers
        batcher.prepare(sprites);
        batcher.writeVertices(sprites, vertexMemory);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(batcher.batches().size() == usize{16} * 3); // three layers, sixteen textures each
}
