#pragma once

// The components that make a scene visible: cameras and sprites (docs/architecture/renderer.md#inputs-render-
// data-not-entities). The extraction system turns them into the renderer's FramePacket.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/renderer/render_target.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/render_enum_names.hpp>
#include <teserra/scene/tileset.hpp>

#include <optional>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A view of the scene. An entity with a Camera and a Transform renders the scene from its GlobalTransform
/// every frame; the camera looks down its local -Z axis (ADR-0024). It is the renderer's camera description
/// used as a component: projection, viewport, order and clear color.
///
///     const ecs::Entity camera = level.spawn();
///     level.add<Transform>(camera);
///     level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 18.0F}});
using Camera = renderer::Camera;
using renderer::Orthographic;
using renderer::Perspective;
using renderer::SpriteBlend;
using renderer::UvRect;

/// Draws a textured quad at an entity's GlobalTransform. The fields are those of renderer::SpriteDrawItem
/// without the world matrix, which comes from the entity. The sprite keeps its texture and material loaded.
///
///     level.add<SpriteRenderer>(hero, SpriteRenderer{.texture =
///     app.assets().load<Texture>("assets://hero.png"),
///                                                    .layer = 10});
struct SpriteRenderer {
    /// The texture. Textures made in code are assets too: `assets.load<renderer::Texture>(path, create)`. A
    /// sprite whose texture is not ready (a null asset, or a failed load without a fallback) is not drawn.
    assets::Asset<renderer::Texture> texture{};
    /// The directions the texture's surface faces, laid out like it (renderer::SpriteDrawItem::normalMap,
    /// docs/architecture/renderer.md#normal-maps): a lit sprite with one is lit by the direction to each
    /// light. Its colors are directions, so load it with `"srgb": false` in its import settings
    /// (docs/architecture/assets.md). Not ready, or null: lit as a flat sprite.
    assets::Asset<renderer::Texture> normalMap{};
    /// Shows the texture of this camera render target (renderer::Renderer::createRenderTarget()) instead of
    /// `texture`, e.g. a minimap. A destroyed target is not drawn.
    renderer::RenderTargetHandle renderTarget{};
    /// The part of the texture shown, top-left origin.
    UvRect uv{};
    /// World units, before the transform's scale.
    Vec2 size{1.0F};
    /// The point of the image at the entity's position, normalized like UVs: {0, 0} is the image's top-left
    /// corner, {1, 1} its bottom-right one.
    Vec2 pivot{0.5F};
    /// Multiplies the texture, in linear values.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// A flash over the sprite: toward flash.rgb by flash.a (renderer::SpriteDrawItem::flash). A white hit
    /// flash is {1, 1, 1, 1}, fading by lowering a.
    Color flash{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    /// How the sprite combines with what is behind it.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// Not darkened by 2D lighting (renderer::SpriteDrawItem::emissive): it draws above every lit sprite,
    /// whatever their layers.
    bool emissive = false;
    /// Draws with this material instance instead of the built-in one (renderer::SpriteDrawItem::material);
    /// a null asset uses the built-in one. Change its parameters with `material.edit().set(...)`.
    assets::Asset<renderer::MaterialInstance> material{};
    /// Higher layers draw over lower ones.
    i16 layer = 0;
    /// Orders sprites within a layer: higher values draw later, on top. A YSort on the entity sets it from
    /// the entity's height instead.
    f32 sortDepth = 0.0F;
    /// Hidden sprites are not extracted.
    bool visible = true;
};

/// Bends the picture of the entity's SpriteRenderer (part of #591, docs/architecture/renderer.md#deformed-
/// sprites): the sprite draws as a grid of `columns` x `rows` cells over its rectangle instead of one quad,
/// and each corner of the grid moves by its offset. A flag in the wind, a jelly that squashes, a rope bridge,
/// a wobble on a hit. The texture, UVs, tint, flash, blend, layer and depth are the sprite's; the grid's
/// corners keep their UVs, so the picture stretches with them.
///
///     SpriteDeform& wave = level.add<SpriteDeform>(flag, SpriteDeform{.columns = 8, .rows = 1});
///     wave.offset(8, 0).y = std::sin(time) * 0.2F; // the free top corner rises and falls
struct SpriteDeform {
    /// Cells across the sprite, at least 1.
    u32 columns = 4;
    /// Cells down the sprite, at least 1.
    u32 rows = 4;
    /// How far each corner of the grid moves, in the sprite's space (world units before the transform, x
    /// right and y up), row by row from the image's top-left corner: (columns + 1) * (rows + 1) of them.
    /// Missing ones stay where they are.
    std::vector<Vec2> offsets{};

    /// How many corners the grid has.
    [[nodiscard]] usize cornerCount() const noexcept { return usize{columns + 1} * usize{rows + 1}; }
    /// The offset of the corner at `column` (0 to columns, from the left) and `row` (0 to rows, from the
    /// top), making room for every corner first.
    [[nodiscard]] Vec2& offset(u32 column, u32 row);
};

/// A SpriteRenderer that shows region `region` of `sheet`: the sheet's texture, the region's UVs and its size
/// in world units. The other fields keep their defaults. The sprite keeps the sheet's texture loaded.
///
///     level.add<SpriteRenderer>(coin, spriteFromSheet(sheet, *sheet.find("coin")));
[[nodiscard]] SpriteRenderer spriteFromSheet(const renderer::SpriteSheet& sheet, usize region);

/// Like spriteFromSheet(sheet, region) for the region named `name`; std::nullopt if the sheet has none.
[[nodiscard]] std::optional<SpriteRenderer> spriteFromSheet(const renderer::SpriteSheet& sheet,
                                                            std::string_view name);

/// Draws the Tilemap of its entity, placed by the entity's GlobalTransform, with the tiles of `tileset`.
/// Tilemap layer i draws at sprite layer `layer + i * layerSpacing`, before the sprites of that layer, or
/// among them by height when `ySortLayers` sorts it; a spacing above 1 leaves layers for sprites between
/// tile layers.
///
///     level.add<Tilemap>(map, std::move(tiles));
///     level.add<TilemapRenderer>(map, TilemapRenderer{.tileset = tileset, .layerSpacing = 10});
struct TilemapRenderer {
    /// The tiles' art, kept loaded. A tileset made in code is an asset too: `assets.load<Tileset>(path,
    /// create)`. A tilemap whose tileset is not ready is not drawn.
    assets::Asset<Tileset> tileset{};
    /// Multiplies every tile, in linear values.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// How the tiles combine with what is behind them.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// The sprite layer of the first tilemap layer.
    i16 layer = 0;
    /// Sprite layers between consecutive tilemap layers.
    i16 layerSpacing = 1;
    /// The tilemap layers drawn among the sprites of their sprite layer by height (docs/architecture/
    /// renderer.md#y-sorting): bit i sorts layer i, for the first 32 layers. Each row of tiles of such a
    /// layer gets the depth of its bottom edge (ySortDepth() of its height), so a sprite with a YSort whose
    /// feet are above that edge draws behind the row and one below it in front. The other layers draw under
    /// every sprite of their sprite layer.
    u32 ySortLayers = 0;
    /// Hidden tilemaps are not extracted.
    bool visible = true;
};

/// The sort depth of something whose base is at world height `worldY`: minus that height, so what is lower
/// on the screen draws later, on top. YSort and y-sorted tile layers use it.
[[nodiscard]] constexpr f32 ySortDepth(f32 worldY) noexcept {
    return -worldY;
}

/// Draws the entity's sprite (SpriteRenderer) and skinned mesh (SkinnedMeshRenderer) by height, for top-down
/// and isometric games (docs/architecture/renderer.md#y-sorting): their sortDepth is replaced by
/// ySortDepth() of the height of the entity's GlobalTransform plus `offset`, so a character lower on the
/// screen draws over one behind it, and over or under the rows of y-sorted tile layers
/// (TilemapRenderer::ySortLayers) of the same sprite layer. Only the frame packet changes.
///
///     level.add<SpriteRenderer>(hero, SpriteRenderer{.texture = heroTexture, .pivot = {0.5F, 1.0F}});
///     level.add<YSort>(hero);   // sorts by the feet: the pivot is at the bottom
struct YSort {
    /// Moves the point that sorts up from the entity's position, in world units: a sprite whose pivot is at
    /// its center sorts by its feet with minus half its height.
    f32 offset = 0.0F;
};

/// The render layer `index` (0 to 31) as a mask of one bit, for RenderLayers::mask and Camera::layerMask.
[[nodiscard]] constexpr u32 renderLayer(u32 index) noexcept {
    return index < 32 ? (1U << index) : 0U;
}

/// The render layers an entity's sprite, text, tilemap, meshes and particles are on, one bit each
/// (docs/architecture/renderer.md#render-layers). A camera draws only what shares a layer with its
/// Camera::layerMask, so a minimap camera can leave the HUD out, or the camera of a group with its own
/// effect draw only that group into its target. Without the component an entity is on layer 0.
///
///     level.add<RenderLayers>(ghost, RenderLayers{.mask = renderLayer(3)});
///     level.add<Camera>(spectral, Camera{.target = glowTarget, .layerMask = renderLayer(3)});
struct RenderLayers {
    /// The layers, one bit each; 0 shows the entity in no view.
    u32 mask = renderer::kDefaultRenderLayers;
};

/// The mask of `layers`, a RenderLayers of an entity or null for one without: renderer::kDefaultRenderLayers
/// then.
[[nodiscard]] constexpr u32 renderLayersOf(const RenderLayers* layers) noexcept {
    return layers != nullptr ? layers->mask : renderer::kDefaultRenderLayers;
}

/// Draws a pixel-art scene on whole art pixels, so it does not shimmer as things move, while Transforms keep
/// exact positions. A resource of the scene: with it, extraction moves each sprite so that its quad's
/// bottom-left corner is on a whole art pixel, and rounds the positions of orthographic cameras and tilemaps
/// to whole art pixels. Only the FramePacket changes. Collisions and game logic still see exact positions.
///
///     level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 16.0F});
///
/// A sprite whose size is a whole number of art pixels then has every edge on a pixel. Rotated sprites are
/// moved the same way, though their edges cannot all be on pixels.
struct PixelSnap {
    /// Art pixels per world unit, as in the game's sprite sheets; above 0.
    f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit;
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::renderer::Camera, "Camera");
TESERRA_COMPONENT(teserra::scene::SpriteRenderer, "SpriteRenderer");
TESERRA_COMPONENT(teserra::scene::SpriteDeform, "SpriteDeform");
TESERRA_COMPONENT(teserra::scene::TilemapRenderer, "TilemapRenderer");
TESERRA_COMPONENT(teserra::scene::PixelSnap, "PixelSnap");
TESERRA_COMPONENT(teserra::scene::YSort, "YSort");
TESERRA_COMPONENT(teserra::scene::RenderLayers, "RenderLayers");
TESERRA_FIELDS(teserra::renderer::Camera, viewport, order, clearColor, layerMask);
TESERRA_FIELDS(teserra::scene::SpriteRenderer, size, pivot, tint, blend, emissive, layer, sortDepth, visible);
TESERRA_FIELDS(teserra::scene::SpriteDeform, columns, rows);
TESERRA_FIELDS(teserra::scene::TilemapRenderer, tint, blend, layer, layerSpacing, ySortLayers, visible);
TESERRA_FIELDS(teserra::scene::YSort, offset);
TESERRA_FIELDS(teserra::scene::RenderLayers, mask);
