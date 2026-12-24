#pragma once

// 2D lighting (docs/architecture/renderer.md#2d-lighting): point lights on entities, the outlines that cast
// their shadows, and the darkness they light, a resource of every Scene. Render extraction puts them into the
// renderer's FramePacket.
//
//   level.world().resource<AmbientLight>().color = {.r = 0.05F, .g = 0.05F, .b = 0.1F, .a = 1.0F};
//   const ecs::Entity torch = level.spawn();
//   level.add<Transform>(torch);
//   level.add<PointLight2D>(torch, PointLight2D{.color = {.r = 1.0F, .g = 0.7F, .b = 0.3F, .a = 1.0F},
//                                               .radius = 5.0F,
//                                               .flicker = 0.2F});

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace teserra::scene {

/// A round light at the entity's GlobalTransform: color * intensity * (1 - distance / radius)^falloff is
/// added to the darkness around it.
struct PointLight2D {
    /// Linear; alpha is not used.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// Multiplies the color.
    f32 intensity = 1.0F;
    /// World units, before the transform's scale (the larger of its x and y), as a sprite's size is.
    f32 radius = 4.0F;
    /// How fast the light fades toward its radius: 1 is linear, higher values keep it near the center. At
    /// least kMinLightFalloff.
    f32 falloff = 2.0F;
    /// The share of the intensity the light flickers by: 0 is steady, 1 can go dark.
    f32 flicker = 0.0F;
    /// Flickers per second of game time.
    f32 flickerRate = 8.0F;
    /// Hidden lights are not extracted.
    bool visible = true;
    /// How high the light is above the sprites, as a share of its radius: how steeply it falls on
    /// normal-mapped sprites (docs/architecture/renderer.md#normal-maps). Low lights rake across them and
    /// light the edges facing them; high ones light them more evenly.
    f32 height = 0.5F;
    /// Whether LightOccluder2D outlines block the light (ADR-0047, docs/architecture/renderer.md#shadows).
    bool shadows = false;
    /// With shadows: the radius of the light's source in world units, before the transform's scale. 0 casts
    /// hard shadows; a larger source a wider soft edge, traced from AmbientLight::shadowSamples points of it.
    /// At most half the radius.
    f32 shadowSoftness = 0.0F;
};

/// An outline that blocks the light of PointLight2Ds with shadows (ADR-0047): a closed polygon (a crate, a
/// pillar) or an open line (a wall, a fence), in the entity's space, placed by its GlobalTransform. Each edge
/// blocks light from both sides, so the occluder is in its own shadow beyond its near edges.
struct LightOccluder2D {
    /// The outline's corners, in the entity's space.
    std::vector<Vec2> points{};
    /// Whether the last point joins the first.
    bool closed = true;
    /// Hidden occluders block nothing.
    bool visible = true;
};

/// Smaller falloffs count as this one.
inline constexpr f32 kMinLightFalloff = 0.01F;

/// The most points a soft shadow is traced from (AmbientLight::shadowSamples).
inline constexpr u32 kMaxShadowSamples = 8;

/// The light everything gets without any PointLight2D, a resource of every Scene. White without lights draws
/// as if there were no lighting; darker values bring the lights out.
struct AmbientLight {
    /// Linear; alpha is not used.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The light buffer's size as a fraction of each view's (renderer::FramePacket::lightScale): lower is
    /// cheaper and softer.
    f32 bufferScale = 0.5F;
    /// Shows the light buffer instead of applying it, for debugging.
    bool showBuffer = false;
    /// Pixel-art lights: the light buffer has one texel per art pixel (the scene's PixelSnap gives its size)
    /// on a grid fixed in the world, sampled nearest, so light falls on the art in the same squares it is
    /// drawn in; bufferScale is not used. Without a PixelSnap, and in perspective views, lights stay smooth.
    bool pixelated = false;
    /// With pixelated: the steps of each light's falloff (0 smooth), and whether neighboring steps are mixed
    /// by an ordered dither.
    u32 bands = 0;
    /// Whether neighboring steps of the falloff are mixed by an ordered dither.
    bool dither = false;
    /// How many points of a soft light's source its shadows are traced from (PointLight2D::shadowSoftness),
    /// 1 to kMaxShadowSamples: more gives a smoother soft edge and costs more at extraction and on the GPU.
    u32 shadowSamples = 4;
    /// False draws the scene as if it had no lights and no darkness (extraction leaves both out), to compare
    /// a lit frame with an unlit one, such as from the debug UI's Renderer window. Lights and ambient are
    /// kept.
    bool enabled = true;
};

/// What flicker multiplies `light`'s intensity by at `seconds`, from 1 - flicker to 1: smooth, and the same
/// for the same seed and time.
[[nodiscard]] f32 flickerFactor(const PointLight2D& light, u32 seed, f64 seconds) noexcept;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::PointLight2D, "PointLight2D");
TESERRA_COMPONENT(teserra::scene::AmbientLight, "AmbientLight");
TESERRA_COMPONENT(teserra::scene::LightOccluder2D, "LightOccluder2D");
TESERRA_FIELDS(teserra::scene::LightOccluder2D, closed, visible);

template <>
struct teserra::ecs::ComponentFields<teserra::scene::PointLight2D> {
    static constexpr std::array<FieldDescriptor, 10> kFields{{
        {.name = "color", .offset = offsetof(teserra::scene::PointLight2D, color), .type = FieldType::Color},
        {.name = "intensity",
         .offset = offsetof(teserra::scene::PointLight2D, intensity),
         .type = FieldType::F32},
        {.name = "radius", .offset = offsetof(teserra::scene::PointLight2D, radius), .type = FieldType::F32},
        {.name = "falloff",
         .offset = offsetof(teserra::scene::PointLight2D, falloff),
         .type = FieldType::F32},
        {.name = "flicker",
         .offset = offsetof(teserra::scene::PointLight2D, flicker),
         .type = FieldType::F32},
        {.name = "flickerRate",
         .offset = offsetof(teserra::scene::PointLight2D, flickerRate),
         .type = FieldType::F32},
        {.name = "visible",
         .offset = offsetof(teserra::scene::PointLight2D, visible),
         .type = FieldType::Bool},
        {.name = "height", .offset = offsetof(teserra::scene::PointLight2D, height), .type = FieldType::F32},
        {.name = "shadows",
         .offset = offsetof(teserra::scene::PointLight2D, shadows),
         .type = FieldType::Bool},
        {.name = "shadowSoftness",
         .offset = offsetof(teserra::scene::PointLight2D, shadowSoftness),
         .type = FieldType::F32},
    }};
};

template <>
struct teserra::ecs::ComponentFields<teserra::scene::AmbientLight> {
    static constexpr std::array<FieldDescriptor, 5> kFields{{
        {.name = "color", .offset = offsetof(teserra::scene::AmbientLight, color), .type = FieldType::Color},
        {.name = "bufferScale",
         .offset = offsetof(teserra::scene::AmbientLight, bufferScale),
         .type = FieldType::F32},
        {.name = "showBuffer",
         .offset = offsetof(teserra::scene::AmbientLight, showBuffer),
         .type = FieldType::Bool},
        {.name = "enabled",
         .offset = offsetof(teserra::scene::AmbientLight, enabled),
         .type = FieldType::Bool},
        {.name = "shadowSamples",
         .offset = offsetof(teserra::scene::AmbientLight, shadowSamples),
         .type = FieldType::U32},
    }};
};
