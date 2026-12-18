#include <teserra/renderer/sprite_batcher.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace teserra::renderer {

namespace {

// Bits of the sort key, from the top.
constexpr u32 kDepthBits = 24;
constexpr u32 kBatchBits = 24;
// The batch id: the texture's slot index, 6 bits of the material instance, and the 2 bits of the blend mode.
// The material bits only group sprites; batches compare the instances themselves.
constexpr u32 kBlendBits = 2;
constexpr u32 kMaterialBits = 6;
constexpr u32 kMaxTextureIndex = (1U << (kBatchBits - kMaterialBits - kBlendBits)) - 1;

u64 materialBits(const MaterialInstance* material) noexcept {
    // Instances are at least 8-byte aligned; the bits above that differ between them.
    return material == nullptr ? 0
                               : ((reinterpret_cast<std::uintptr_t>(material) >> 3U) % 63U) +
                                     1U; // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

// The bits of a float, mapped so that unsigned order is numeric order: negative values have all bits
// flipped, positive ones only the sign bit.
u32 sortableBits(f32 value) noexcept {
    const auto bits = std::bit_cast<u32>(value);
    return (bits & 0x8000'0000U) != 0 ? ~bits : bits | 0x8000'0000U;
}

// std::lround(clamp(value) * 255) without its library call (#559): the integer part, plus one when the
// fraction, which subtracting the integer part gives exactly, is at least a half. Adding 0.5 instead would
// round up the floats just below a half.
u8 unorm8(f32 value) noexcept {
    const f32 scaled = std::clamp(value, 0.0F, 1.0F) * 255.0F;
    const auto whole = static_cast<u32>(scaled);
    return static_cast<u8>(whole + (scaled - static_cast<f32>(whole) >= 0.5F ? 1U : 0U));
}

// Sorts by key, stably, with an LSD radix sort of 8-bit digits (#561): one pass counts every digit, then each
// digit the keys do not all share scatters them into the other buffer. `keys` holds the result; `scratch` is
// the other buffer, kept for the next frame.
template <typename Keyed>
void radixSortByKey(std::vector<Keyed>& keys, std::vector<Keyed>& scratch) {
    constexpr u32 kDigitBits = 8;
    constexpr u32 kDigits = 64 / kDigitBits;
    constexpr u32 kBuckets = 1U << kDigitBits;
    if (keys.size() < 2) {
        return;
    }
    std::array<std::array<u32, kBuckets>, kDigits> counts{};
    for (const Keyed& keyed : keys) {
        for (u32 digit = 0; digit < kDigits; ++digit) {
            ++counts[digit][(keyed.key >> (digit * kDigitBits)) & (kBuckets - 1)];
        }
    }
    scratch.resize(keys.size());
    for (u32 digit = 0; digit < kDigits; ++digit) {
        std::array<u32, kBuckets>& offsets = counts[digit];
        const u32 shift = digit * kDigitBits;
        if (offsets[(keys.front().key >> shift) & (kBuckets - 1)] == keys.size()) {
            continue; // every key has this digit: the pass would not move anything
        }
        u32 offset = 0;
        for (u32& bucket : offsets) {
            offset += std::exchange(bucket, offset);
        }
        for (const Keyed& keyed : keys) {
            scratch[offsets[(keyed.key >> shift) & (kBuckets - 1)]++] = keyed;
        }
        keys.swap(scratch);
    }
}

// Moves the sprites marked last after the others, keeping the order within each group.
template <typename Keyed>
void stablePartitionLast(std::vector<Keyed>& keys, std::vector<Keyed>& scratch) {
    const auto lastCount =
        static_cast<usize>(std::ranges::count_if(keys, [](const Keyed& keyed) { return keyed.last; }));
    if (lastCount == 0 || lastCount == keys.size()) {
        return;
    }
    scratch.resize(keys.size());
    usize first = 0;
    usize last = keys.size() - lastCount;
    for (const Keyed& keyed : keys) {
        scratch[keyed.last ? last++ : first++] = keyed;
    }
    keys.swap(scratch);
}

} // namespace

u64 drawOrderKey(i16 layer, f32 sortDepth) noexcept {
    const u64 layerBits = static_cast<u16>(static_cast<i32>(layer) + 32768); // -32768 sorts first
    const u64 depth = sortableBits(sortDepth) >> (32 - kDepthBits);
    return (layerBits << kDepthBits) | depth;
}

u64 spriteSortKey(const SpriteDrawItem& sprite) noexcept {
    const u32 textureIndex = sprite.texture.index();
    TESERRA_ASSERT(textureIndex <= kMaxTextureIndex, "Sprite texture slot {} does not fit the sort key",
                   textureIndex);
    const u64 batch = (u64{textureIndex & kMaxTextureIndex} << (kMaterialBits + kBlendBits)) |
                      (materialBits(sprite.material) << kBlendBits) | static_cast<u64>(sprite.blend);
    return (drawOrderKey(sprite.layer, sprite.sortDepth) << kBatchBits) | batch;
}

SpriteBatcher::SpriteBatcher(u32 maxSpritesPerBatch)
    : m_maxSpritesPerBatch(maxSpritesPerBatch) {
    TESERRA_ASSERT(maxSpritesPerBatch > 0 && maxSpritesPerBatch <= kMaxSpritesPerBatch,
                   "SpriteBatcher: {} sprites per batch; it must be 1 to {}", maxSpritesPerBatch,
                   kMaxSpritesPerBatch);
}

void SpriteBatcher::prepare(std::span<const SpriteDrawItem> sprites, bool emissiveLast) {
    m_keys.clear();
    for (u32 index = 0; index < sprites.size(); ++index) {
        m_keys.push_back({.key = spriteSortKey(sprites[index]),
                          .index = index,
                          .last = emissiveLast && sprites[index].emissive});
    }
    // Both sorts are stable and the keys start in sprite order, so equal keys keep their order and the frame
    // does not flicker.
    radixSortByKey(m_keys, m_scratch);
    stablePartitionLast(m_keys, m_scratch);

    m_order.clear();
    m_batches.clear();
    for (const Keyed& keyed : m_keys) {
        const SpriteDrawItem& sprite = sprites[keyed.index];
        const auto position = static_cast<u32>(m_order.size());
        m_order.push_back(keyed.index);
        const bool emissive = keyed.last;
        if (!m_batches.empty()) {
            SpriteBatch& last = m_batches.back();
            if (last.texture == sprite.texture && last.blend == sprite.blend &&
                last.material == sprite.material && last.emissive == emissive &&
                last.spriteCount < m_maxSpritesPerBatch) {
                ++last.spriteCount;
                continue;
            }
        }
        m_batches.push_back({.texture = sprite.texture,
                             .blend = sprite.blend,
                             .material = sprite.material,
                             .firstSprite = position,
                             .spriteCount = 1,
                             .emissive = emissive});
    }
}

void SpriteBatcher::writeVertices(std::span<const SpriteDrawItem> sprites,
                                  std::span<std::byte> destination) const {
    TESERRA_ASSERT(destination.size() >= vertexBytes(),
                   "SpriteBatcher::writeVertices: {} bytes for {} bytes of vertices", destination.size(),
                   vertexBytes());
    if (destination.size() < vertexBytes()) {
        return;
    }
    // The image corners in UV order (top-left origin), in the vertex order of the index pattern.
    constexpr std::array<Vec2, 4> kCorners{Vec2{0.0F, 0.0F}, Vec2{0.0F, 1.0F}, Vec2{1.0F, 1.0F},
                                           Vec2{1.0F, 0.0F}};
    std::byte* out = destination.data();
    for (const u32 index : m_order) {
        const SpriteDrawItem& sprite = sprites[index];
        const std::array<u8, 4> color{unorm8(sprite.tint.r), unorm8(sprite.tint.g), unorm8(sprite.tint.b),
                                      unorm8(sprite.tint.a)};
        const std::array<u8, 4> flash{unorm8(sprite.flash.r), unorm8(sprite.flash.g), unorm8(sprite.flash.b),
                                      unorm8(sprite.flash.a)};
        // world * (x, y, 0, 1) for each corner, from the image's axes in world space: the quad lies in the
        // local z = 0 plane, so the third column never contributes (#559). Local space has +Y up while the
        // image's rows go down, so the image's down axis is the world's -Y column.
        const Vec3 right = Vec3(sprite.world[0]) * sprite.size.x;
        const Vec3 down = Vec3(sprite.world[1]) * -sprite.size.y;
        const Vec3 topLeft = Vec3(sprite.world[3]) - (right * sprite.pivot.x) - (down * sprite.pivot.y);
        const Vec2 uvSize = sprite.uv.max - sprite.uv.min;
        for (const Vec2& corner : kCorners) {
            const SpriteVertex vertex{
                .position = topLeft + (right * corner.x) + (down * corner.y),
                .uv = sprite.uv.min + (corner * uvSize),
                .color = color,
                .flash = flash,
            };
            std::memcpy(out, &vertex, sizeof(vertex));
            out += sizeof(vertex); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic): checked above
        }
    }
}

} // namespace teserra::renderer
