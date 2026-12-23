#pragma once

// The CPU side of the sprite batcher (docs/architecture/renderer.md#sprite-batcher): sprites are sorted by a
// 64-bit key, grouped into batches that share a texture and a blend mode, and expanded into four vertices
// each. A steady-state frame allocates nothing.

#include <teserra/assets/texture_sampling.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/sprite_vertex.hpp>
#include <teserra/rhi/handles.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace teserra::renderer {

/// Where something of `layer` and `sortDepth` goes in the draw order of sprites and meshes: the layer (16
/// bits), then sortDepth quantized to 24 bits, in the low 40 bits. Lower keys draw first.
[[nodiscard]] u64 drawOrderKey(i16 layer, f32 sortDepth) noexcept;

/// The 64-bit key that orders sprites: drawOrderKey() of the sprite's layer and sortDepth, then a batch id
/// of the texture, material instance and blend (24 bits), so sprites that may share a batch end up next to
/// each other. An ascending key is the draw order.
[[nodiscard]] u64 spriteSortKey(const SpriteDrawItem& sprite) noexcept;

/// Sprites per batch with 16-bit indices: 4 vertices each, below 65 536.
inline constexpr u32 kMaxSpritesPerBatch = 16383;

/// Consecutive sprites in draw order that one draw call can render.
struct SpriteBatch {
    /// The texture the sprites of the batch share.
    rhi::TextureHandle texture{};
    /// How the batch samples its texture (SpriteDrawItem::sampling).
    assets::TextureSampling sampling{};
    /// The normal map the sprites of the batch share; null for none.
    rhi::TextureHandle normalMap{};
    /// How the sprites combine with what is behind them.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// The material instance of the batch's sprites; null for sprite_unlit.
    const MaterialInstance* material = nullptr;
    /// Index of the batch's first sprite in draw order; its first vertex is firstSprite * 4.
    u32 firstSprite = 0;
    /// How many sprites the batch has.
    u32 spriteCount = 0;
    /// The batch's sprites are emissive (only when prepared with emissive last).
    bool emissive = false;
    /// The render layers its sprites are on (SpriteDrawItem::renderLayers), so a view skips the batch whole.
    u32 renderLayers = kDefaultRenderLayers;
};

/// Sorts and batches a frame's sprites and writes their vertices. Reuse one batcher: its arrays keep their
/// capacity, so frames after the largest one allocate nothing.
class SpriteBatcher {
public:
    /// `maxSpritesPerBatch` is at most kMaxSpritesPerBatch; tests use smaller ones.
    explicit SpriteBatcher(u32 maxSpritesPerBatch = kMaxSpritesPerBatch);

    /// Sorts `sprites` by spriteSortKey() (equal keys keep their order) and builds the batches. A batch
    /// breaks where the texture, its sampling, the normal map, the blend, the material instance or the
    /// render layers change, or when it is full. With `emissiveLast`, emissive sprites come after every other
    /// one, in batches marked emissive.
    void prepare(std::span<const SpriteDrawItem> sprites, bool emissiveLast = false);

    /// The batches of the last prepare(), in draw order.
    [[nodiscard]] std::span<const SpriteBatch> batches() const noexcept { return m_batches; }
    /// Indices into the prepared sprites, in draw order.
    [[nodiscard]] std::span<const u32> order() const noexcept { return m_order; }
    /// The bytes writeVertices() writes for the prepared sprites.
    [[nodiscard]] usize vertexBytes() const noexcept { return m_order.size() * 4 * sizeof(SpriteVertex); }

    /// Writes four vertices per sprite in draw order into `destination`, which holds at least vertexBytes():
    /// top-left, bottom-left, bottom-right and top-right corner, counter-clockwise with +Y up for the index
    /// pattern 0 1 2, 0 2 3. `sprites` are the ones given to prepare().
    void writeVertices(std::span<const SpriteDrawItem> sprites, std::span<std::byte> destination) const;

private:
    struct Keyed {
        u64 key = 0;
        u32 index = 0;
        /// Sorts after every sprite without it: the sprite is emissive and prepared with emissive last.
        bool last = false;
    };

    u32 m_maxSpritesPerBatch;
    std::vector<Keyed> m_keys;
    /// The radix sort's other buffer, reused like m_keys.
    std::vector<Keyed> m_scratch;
    std::vector<u32> m_order;
    std::vector<SpriteBatch> m_batches;
};

} // namespace teserra::renderer
