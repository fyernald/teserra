#pragma once

// The vertex the sprite shaders read (docs/architecture/renderer.md#sprite-batcher): sprite quads, tilemap
// chunks and meshes are all drawn from it.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/pipeline.hpp>

#include <array>

namespace teserra::renderer {

/// A vertex of a sprite quad, a tilemap chunk or a mesh, as the sprite shaders read it.
struct SpriteVertex {
    /// World space.
    Vec3 position{0.0F};
    /// Texture coordinates, (0, 0) at the image's top left.
    Vec2 uv{0.0F};
    /// The tint as RGBA bytes, linear, read as 0..1 floats (Unorm8x4).
    std::array<u8, 4> color{};
    /// SpriteDrawItem::flash, the same way: the color, and in alpha the amount (0 for none).
    std::array<u8, 4> flash{};
};
static_assert(sizeof(SpriteVertex) == 28);

/// The sprite vertex layout as RHI data: one buffer of SpriteVertex.
inline constexpr rhi::VertexBufferLayout kSpriteVertexBuffer{.stride = sizeof(SpriteVertex)};
/// Locations 0 to 3: position (Float3), uv (Float2), color (Unorm8x4), flash (Unorm8x4).
inline constexpr std::array<rhi::VertexAttribute, 4> kSpriteVertexAttributes{{
    {.location = 0, .format = rhi::VertexFormat::Float3, .offset = 0},
    {.location = 1, .format = rhi::VertexFormat::Float2, .offset = 12},
    {.location = 2, .format = rhi::VertexFormat::Unorm8x4, .offset = 20},
    {.location = 3, .format = rhi::VertexFormat::Unorm8x4, .offset = 24},
}};

} // namespace teserra::renderer
