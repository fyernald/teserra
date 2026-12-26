#pragma once

// What the renderer draws in a frame: plain arrays that the scene layer fills and the renderer reads
// (docs/architecture/renderer.md#inputs-render-data-not-entities). The renderer never sees entities.

#include <teserra/assets/texture_sampling.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/camera_data.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/renderer/post_process.hpp>
#include <teserra/renderer/render_target.hpp>
#include <teserra/renderer/sprite_vertex.hpp>
#include <teserra/rhi/handles.hpp>

#include <limits>
#include <numbers>
#include <optional>
#include <vector>

namespace teserra::renderer {

class GpuParticlePool;
class MaterialInstance;

/// The render layers a draw item is on when nothing says otherwise: layer 0 (docs/architecture/renderer.md#
/// render-layers).
inline constexpr u32 kDefaultRenderLayers = 1;
/// Every render layer: what a view draws when nothing says otherwise.
inline constexpr u32 kAllRenderLayers = 0xFFFFFFFFU;

/// Whether a view of `layerMask` draws an item on `renderLayers`: they share a layer.
[[nodiscard]] constexpr bool drawsLayers(u32 layerMask, u32 renderLayers) noexcept {
    return (layerMask & renderLayers) != 0;
}

/// A camera that renders this frame.
struct RenderView {
    /// How the view sees the world and where the camera is.
    CameraData camera{};
    /// What the view's area is cleared to before it is drawn, in linear values.
    Color clearColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// Views render in ascending order; views with the same order keep the order of the packet.
    i32 order = 0;
    /// The part of the target the view covers, normalized: {0, 0} is the top-left corner, {1, 1} the size.
    Rect viewport{.position = Vec2{0.0F}, .size = Vec2{1.0F}};
    /// What the view renders into: a target of the renderer (Renderer::createRenderTarget()), or the null
    /// handle for the main scene target.
    RenderTargetHandle target{};
    /// The render layers the view draws, one bit each: sprites, tilemap chunks, meshes and GPU particles on
    /// none of them are left out of it (drawsLayers()). Lights and debug lines are in every view.
    u32 layerMask = kAllRenderLayers;
};

/// How a sprite of the built-in sprite_unlit material combines with what is behind it; part of the batch id.
/// A sprite with a material uses the material's blend mode instead.
enum class SpriteBlend : u8 {
    /// Straight alpha: color * alpha + destination * (1 - alpha).
    Alpha,
    /// Color already multiplied by alpha: color + destination * (1 - alpha).
    Premultiplied,
    /// Color * alpha added to the destination: glows, particles.
    Additive,
};

/// The part of a texture a sprite shows, in UVs with the origin at the texture's top-left corner (ADR-0024).
struct UvRect {
    /// The top-left corner of the part.
    Vec2 min{0.0F};
    /// The bottom-right corner of the part.
    Vec2 max{1.0F};

    /// Whether both corners are equal.
    friend bool operator==(const UvRect&, const UvRect&) = default;
};

/// One sprite to draw this frame.
struct SpriteDrawItem {
    /// A full 3D transform: 2D games use the z = 0 plane and a rotation about Z.
    Mat4 world{1.0F};
    /// The part of the texture the sprite shows.
    UvRect uv{};
    /// World units.
    Vec2 size{1.0F};
    /// The point of the image at the world transform's origin, normalized like UVs: {0, 0} is the image's
    /// top-left corner, {1, 1} its bottom-right one.
    Vec2 pivot{0.5F};
    /// Multiplies the texture, in linear values.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// A flash over the sprite, in linear values: its color goes to flash.rgb by flash.a (0 none, 1 only the
    /// flash color), keeping the alpha. A multiplying tint cannot make a sprite white; this can. Custom
    /// materials receive it at vertex location 3 and may apply it.
    Color flash{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    /// The sprite's image.
    rhi::TextureHandle texture{};
    /// How `texture` is filtered and wrapped (Texture::sampling()); Default is the sprite filter.
    assets::TextureSampling sampling{};
    /// The directions the image's surface faces, laid out like `texture` (docs/architecture/renderer.md#
    /// normal-maps): red to the right, green up, blue toward the viewer. A lit sprite with one is lit by the
    /// direction to each light; null for none.
    rhi::TextureHandle normalMap{};
    /// How the sprite combines with what is behind it.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// Draws with this material instead of sprite_unlit (docs/architecture/renderer.md#sprite-materials):
    /// its parameters at set 2, `texture` at set 3. The game keeps the instance alive while sprites use it.
    const MaterialInstance* material = nullptr;
    /// Higher layers draw over lower ones.
    i16 layer = 0;
    /// The render layers it is on, one bit each; a view draws it when it shares one (RenderView::layerMask).
    u32 renderLayers = kDefaultRenderLayers;
    /// Orders sprites within a layer: higher values draw later, on top. Top-down games use -y.
    f32 sortDepth = 0.0F;
    /// Not darkened by 2D lighting (docs/architecture/renderer.md#2d-lighting): drawn after the lights are
    /// applied, so above every lit sprite whatever its layer. Bolts, embers, glows.
    bool emissive = false;
};

/// A 2D point light (docs/architecture/renderer.md#2d-lighting): adds color * (1 - distance / radius)^falloff
/// to the light buffer around its position.
struct LightDrawItem {
    /// Where the light is, in world units.
    Vec3 position{0.0F};
    /// World units.
    f32 radius = 4.0F;
    /// Linear, times intensity; may exceed 1.
    Vec3 color{1.0F};
    /// The exponent of the light's falloff toward its radius.
    f32 falloff = 2.0F;
    /// How high the light is above the sprites' plane, in world units: how steeply it falls on normal-mapped
    /// sprites (a low light rakes across them).
    f32 height = 2.0F;
    /// Not used: keeps the instance three times 16 bytes.
    Vec3 reserved{0.0F};
};

/// A light drawn over a part of its square (docs/architecture/renderer.md#shadows): the triangles of
/// FramePacket::lightAreaVertices that its light reaches past the shadows' occluders. A soft shadow is
/// several of them, one per point of the light's source, each with its share of the color.
struct LightAreaDrawItem {
    /// The light, its color already divided among the samples of its source.
    LightDrawItem light{};
    /// The first of its vertices in FramePacket::lightAreaVertices, three a triangle.
    u32 firstVertex = 0;
    /// How many vertices it draws.
    u32 vertexCount = 0;
};

/// One built tilemap chunk to draw this frame (docs/architecture/renderer.md#tilemaps): a static vertex
/// buffer of SpriteVertex quads in world space, from a ChunkMeshCache. It draws with the sprite material,
/// like a batch of sprites, before the sprites of its layer, or among them by depth when it has one.
struct TilemapChunkDrawItem {
    /// Four vertices per quad, in the corner order of SpriteBatcher::writeVertices().
    rhi::BufferHandle vertexBuffer{};
    /// The first of the item's quads in `vertexBuffer`: a chunk can draw in parts, each between parts of its
    /// neighbors.
    u32 firstQuad = 0;
    /// How many quads the item draws, from `firstQuad` on.
    u32 quadCount = 0;
    /// The tileset's texture.
    rhi::TextureHandle texture{};
    /// How `texture` is filtered and wrapped (Texture::sampling()); Default is the tilemap filter.
    assets::TextureSampling sampling{};
    /// How the tiles combine with what is behind them.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// Chunks draw over sprites of lower layers and under sprites of higher layers.
    i16 layer = 0;
    /// The render layers it is on, one bit each; a view draws it when it shares one (RenderView::layerMask).
    u32 renderLayers = kDefaultRenderLayers;
    /// Orders the chunk within its layer, as SpriteDrawItem::sortDepth orders sprites: a chunk draws under
    /// the sprites and meshes of its layer at its depth or above, and over those below it. The default, minus
    /// infinity, puts it under every sprite of its layer; a part of a y-sorted tile layer has the depth of
    /// its row (docs/architecture/renderer.md#y-sorting).
    f32 sortDepth = -std::numeric_limits<f32>::infinity();
};

/// A mesh of triangles to draw this frame (docs/architecture/renderer.md#meshes), such as a part of a skinned
/// character: sprite vertices in world space and their indices, kept in FramePacket::meshVertices and
/// FramePacket::meshIndices. It draws with the sprite material, between the sprites by layer and depth.
struct MeshDrawItem {
    /// The mesh's first vertex in FramePacket::meshVertices.
    u32 firstVertex = 0;
    /// Its vertices, from firstVertex on.
    u32 vertexCount = 0;
    /// The mesh's first index in FramePacket::meshIndices.
    u32 firstIndex = 0;
    /// Three per triangle, each less than vertexCount: they count from firstVertex.
    u32 indexCount = 0;
    /// The mesh's texture.
    rhi::TextureHandle texture{};
    /// How `texture` is filtered and wrapped (Texture::sampling()); Default is the sprite filter.
    assets::TextureSampling sampling{};
    /// How the mesh blends over what is drawn below it.
    SpriteBlend blend = SpriteBlend::Alpha;
    /// Like a sprite's: higher layers draw over lower ones, and higher depths draw later within a layer. A
    /// mesh draws under the sprites of its own layer and depth, and over the tilemap chunks of its layer.
    i16 layer = 0;
    /// The render layers it is on, one bit each; a view draws it when it shares one (RenderView::layerMask).
    u32 renderLayers = kDefaultRenderLayers;
    /// Orders the mesh within its layer, as SpriteDrawItem::sortDepth orders sprites.
    f32 sortDepth = 0.0F;
};

/// What a GPU particle emitter does this frame (ADR-0043): how many particles it spawns and how, and how far
/// its particles move. The values mean what the fields of the same names of scene::ParticleEmitter mean.
struct GpuParticleEmission {
    /// Particles spawned this frame; those past the pool's free slots are dropped.
    u32 spawnCount = 0;
    /// Seconds the particles age and move this frame; 0 holds them where they are.
    f32 deltaTime = 0.0F;
    /// Varies the frame's random values; give each frame and emitter a different one.
    u32 seed = 1;
    /// Where particles spawn, in the space they live in: the emitter's world position for particles in the
    /// world, zero for particles in the emitter's own space.
    Vec2 origin{0.0F};
    /// The turn in radians of the direction and the spawn box: the emitter's rotation for particles in the
    /// world, zero for particles in its own space.
    f32 turn = 0.0F;
    /// Seconds a particle lives, plus or minus up to lifetimeJitter.
    f32 lifetime = 1.0F;
    /// How far a particle's lifetime may be from `lifetime`, in seconds.
    f32 lifetimeJitter = 0.0F;
    /// Units a second at spawn, plus or minus up to speedJitter.
    f32 speed = 1.0F;
    /// How far a particle's speed may be from `speed`, in units a second.
    f32 speedJitter = 0.0F;
    /// The direction of emission in radians, 0 along +x.
    f32 direction = 0.0F;
    /// The width in radians of the cone around `direction`; 2 pi emits in every direction.
    f32 spread = 2.0F * std::numbers::pi_v<f32>;
    /// Half extents of the box around the origin that particles spawn in.
    Vec2 spawnArea{0.0F};
    /// Acceleration in units a second squared.
    Vec2 gravity{0.0F};
    /// The share of velocity lost per second, 0 to 1.
    f32 drag = 0.0F;
    /// A particle's turn at spawn in radians, plus or minus up to startAngleJitter.
    f32 startAngle = 0.0F;
    /// How far a particle's turn at spawn may be from `startAngle`, in radians.
    f32 startAngleJitter = 0.0F;
    /// How fast a particle turns, in radians a second, plus or minus up to angularVelocityJitter.
    f32 angularVelocity = 0.0F;
    /// How far a particle's turning speed may be from `angularVelocity`, in radians a second.
    f32 angularVelocityJitter = 0.0F;
};

/// A GPU particle emitter to simulate and draw this frame (docs/architecture/renderer.md#gpu-particles): the
/// sprite pass steps its pool on the GPU, then draws its live particles with one indirect draw, after the
/// sprites and meshes of its layer and under higher layers. Its particles are not sorted among themselves.
struct GpuParticleDrawItem {
    /// The particles' storage on the GPU, which the caller keeps alive while items use it. A pool is stepped
    /// once a frame: a second item with the same pool draws it again and spawns nothing.
    GpuParticlePool* pool = nullptr;
    /// What the pool spawns and how far its particles move this frame.
    GpuParticleEmission emission{};
    /// Places the particles' space in the world: the identity for particles in the world, the emitter's
    /// transform for particles in its own space.
    Mat4 world{1.0F};
    /// The image of every particle.
    rhi::TextureHandle texture{};
    /// How `texture` is filtered and wrapped (Texture::sampling()); Default is the sprite filter.
    assets::TextureSampling sampling{};
    /// How the particles blend over what is drawn under them.
    SpriteBlend blend = SpriteBlend::Additive;
    /// The particles draw over the sprites, chunks and meshes of this layer and lower ones.
    i16 layer = 0;
    /// The render layers it is on, one bit each; a view draws it when it shares one (RenderView::layerMask).
    u32 renderLayers = kDefaultRenderLayers;
};

/// The render data of one frame. Reuse one packet from frame to frame and clear() it: the vectors keep
/// their capacity, so a steady-state frame allocates nothing.
struct FramePacket {
    /// One per camera, so split screen and minimaps need no new data model.
    std::vector<RenderView> views;
    /// Drawn in the order of spriteSortKey() (<teserra/renderer/sprite_batcher.hpp>).
    std::vector<SpriteDrawItem> sprites;
    /// Drawn by layer; chunks of the same layer keep their order.
    std::vector<TilemapChunkDrawItem> tilemapChunks;
    /// Drawn with the sprites by layer and depth; meshes of the same layer and depth keep their order.
    std::vector<MeshDrawItem> meshes;
    /// The vertices of `meshes`.
    std::vector<SpriteVertex> meshVertices;
    /// The indices of `meshes`.
    std::vector<u32> meshIndices;
    /// Drawn by layer, after the sprites of their layer; items of the same layer keep their order.
    std::vector<GpuParticleDrawItem> gpuParticles;
    /// Debug lines in world space, two vertices each (DebugDrawList), drawn over everything by the debug
    /// pass.
    std::vector<DebugVertex> debugLines;
    /// Debug lines drawn under the scene, before its sprites (DebugUnderlay), by the debug pass of
    /// DebugLayer::Under.
    std::vector<DebugVertex> debugUnderlay;
    /// Game UI (docs/adr/0032-game-ui.md): drawn into the output after the scene is composited, through
    /// uiView, sorted like sprites. Neither is affected by the scene target or the cameras.
    std::vector<SpriteDrawItem> uiSprites;
    /// The UI's view; without it the UI is not drawn. Its viewport and clear color are ignored: the UI covers
    /// the output and draws over it.
    std::optional<RenderView> uiView;
    /// 2D lighting of the scene target's views: with lights, or an ambient other than white, they are
    /// darkened to `ambient` and lit by `lights` and `lightAreas`; without both, drawing is unchanged.
    std::vector<LightDrawItem> lights;
    /// Lights with shadows: each draws the triangles it reaches instead of its whole square.
    std::vector<LightAreaDrawItem> lightAreas;
    /// The triangles of `lightAreas`, in world units.
    std::vector<Vec2> lightAreaVertices;
    /// The light of the scene where no light shines, in linear values.
    Color ambient{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The light buffer's size as a fraction of each view's.
    f32 lightScale = 0.5F;
    /// Shows the light buffer instead of applying it, for debugging.
    bool showLightBuffer = false;
    /// Pixel-art lights (docs/architecture/renderer.md#2d-lighting): above 0, the light buffer of an
    /// orthographic view has one texel per 1 / lightPixelsPerUnit world units, on a grid fixed in the world,
    /// and is sampled nearest; lightScale is not used for it. Other views are lit as with 0.
    f32 lightPixelsPerUnit = 0.0F;
    /// With lightPixelsPerUnit: the steps of each light's falloff, 0 for a smooth one, and whether
    /// neighboring steps are mixed by an ordered (Bayer 4x4) dither.
    u32 lightBands = 0;
    /// Whether neighboring steps of the light's falloff are mixed by a dither; see `lightBands`.
    bool lightDither = false;

    /// The effects over the main scene target (docs/architecture/renderer.md#post-processing).
    PostProcess post{};

    /// Whether the lighting applies.
    [[nodiscard]] bool lit() const noexcept {
        return !lights.empty() || !lightAreas.empty() || ambient.r != 1.0F || ambient.g != 1.0F ||
               ambient.b != 1.0F;
    }

    /// Empties every array, keeping the memory.
    void clear() noexcept {
        views.clear();
        sprites.clear();
        tilemapChunks.clear();
        meshes.clear();
        meshVertices.clear();
        meshIndices.clear();
        gpuParticles.clear();
        debugLines.clear();
        debugUnderlay.clear();
        uiSprites.clear();
        uiView.reset();
        lights.clear();
        lightAreas.clear();
        lightAreaVertices.clear();
        ambient = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        lightScale = 0.5F;
        showLightBuffer = false;
        lightPixelsPerUnit = 0.0F;
        lightBands = 0;
        lightDither = false;
        post = {};
    }
};

} // namespace teserra::renderer
