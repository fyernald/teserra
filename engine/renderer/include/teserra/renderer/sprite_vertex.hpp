#pragma once

// The vertex the sprite shaders read (docs/architecture/renderer.md#sprite-batcher): sprite quads, tilemap
// chunks and meshes are all drawn from it.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/pipeline.hpp>

#include <algorithm>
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

/// `value` clamped to 0..1 as a byte, rounded to the nearest: how SpriteVertex stores a channel. It is
/// std::lround(clamp(value) * 255) without its library call (#559): the integer part, plus one when the
/// fraction, which subtracting the integer part gives exactly, is at least a half. Adding 0.5 instead would
/// round up the floats just below a half.
[[nodiscard]] constexpr u8 unorm8(f32 value) noexcept {
    const f32 scaled = std::clamp(value, 0.0F, 1.0F) * 255.0F;
    const auto whole = static_cast<u32>(scaled);
    return static_cast<u8>(whole + (scaled - static_cast<f32>(whole) >= 0.5F ? 1U : 0U));
}

/// `color` as the bytes of SpriteVertex::color or SpriteVertex::flash.
[[nodiscard]] constexpr std::array<u8, 4> unorm8(const Color& color) noexcept {
    return {unorm8(color.r), unorm8(color.g), unorm8(color.b), unorm8(color.a)};
}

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
