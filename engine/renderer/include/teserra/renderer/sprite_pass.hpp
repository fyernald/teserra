#pragma once

// The sprite pass (docs/architecture/renderer.md#sprite-batcher): draws FramePacket::sprites with the
// built-in sprite_unlit material, one draw call per batch of SpriteBatcher, and the tilemap chunks, meshes
// and GPU particles between them.

#include <teserra/assets/texture_sampling.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/renderer/pipeline_cache.hpp>
#include <teserra/renderer/render_pass.hpp>
#include <teserra/renderer/sprite_batcher.hpp>
#include <teserra/renderer/upload_ring.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/format.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/sampler.hpp>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::renderer {

class GpuParticleRenderer;
class Lighting2D;

/// Creation parameters of the sprite pass.
struct SpritePassConfig {
    /// How sprite textures are filtered when scaled; pixel art wants Nearest. A texture whose import settings
    /// name a "filter" (Texture::sampling()) is filtered so instead.
    rhi::Filter filter = rhi::Filter::Linear;
    /// How tilemap chunk textures are filtered, unless theirs name a filter. Nearest keeps neighboring tiles
    /// from bleeding into each other at any zoom.
    rhi::Filter tilemapFilter = rhi::Filter::Nearest;
};

/// What the last frame drew, for counters and tests.
struct SpritePassStats {
    /// The sprites of the packet that were drawn.
    u32 sprites = 0;
    /// The batches the sprites made.
    u32 batches = 0;
    /// Tilemap chunk draw items of the packet with quads (a chunk can be several).
    u32 tilemapChunks = 0;
    /// Meshes of the packet with triangles.
    u32 meshes = 0;
    /// Sprite batches, tilemap chunks and meshes drawn, over all views, and the UI's batches.
    u32 drawCalls = 0;
    /// UI sprites of the packet (drawOverlay()).
    u32 uiSprites = 0;
    /// GPU particle pools stepped on the GPU (FramePacket::gpuParticles).
    u32 gpuParticlePools = 0;
    /// 2D lights of a lit frame: the whole squares, and the areas of lights with shadows (a soft one counts
    /// once per sample).
    u32 lights = 0;
};

/// Draws the frame's sprites for every view, in SpriteBatcher order, its tilemap chunks, each before the
/// first sprite or mesh of its layer or a higher one, its meshes, each before the first sprite whose
/// drawOrderKey() is not lower than the mesh's, and its GPU particles, each after the sprites, chunks and
/// meshes of its layer and before those of higher layers. The GPU particles' pools are stepped in a compute
/// pass before the first render pass (ADR-0043). Consecutive views with the same target share a render pass;
/// the first pass into a target clears its color to the view's clear color and its depth to 1. The scene
/// target is cleared even when no view renders into it. Sprites, chunks and meshes whose texture is the
/// target being drawn (a minimap seen by its own camera) are left out of that target. Pipelines (one per
/// target layout and blend mode) and the bind group of each texture are created when first needed and kept,
/// so a steady-state frame creates no GPU objects and allocates nothing.
///
/// Sprites with a material (SpriteDrawItem::material) draw with its shaders and state, from a pipeline cache:
/// the frame's camera at set 0, the instance's group at set 2, and the sprite's texture at set 3 binding 0
/// (`layout(set = 3, binding = 0) uniform sampler2D spriteTexture;`), sampled with the sprite filter. Sprites
/// whose instance has a texture slot without a texture are left out.
class SpritePass final : public RenderPass {
public:
    /// `frameLayout` is Renderer::frameGroupLayout(), set 0 of the pass's pipelines.
    [[nodiscard]] static Result<std::unique_ptr<SpritePass>>
    create(rhi::Device& device, rhi::BindGroupLayoutHandle frameLayout, const SpritePassConfig& config = {});
    ~SpritePass() override;

    SpritePass(const SpritePass&) = delete;
    SpritePass& operator=(const SpritePass&) = delete;
    SpritePass(SpritePass&&) = delete;
    SpritePass& operator=(SpritePass&&) = delete;

    /// RenderPass interface: "Sprites", writing SceneColor.
    [[nodiscard]] std::string_view name() const override { return "Sprites"; }
    void declare(PassBuilder& builder) override;
    void execute(PassContext& context, rhi::CommandList& commands) override;

    /// Draws `sprites` through `camera` over what `target` holds, covering it: the UI, after the scene is
    /// composited (UiPass). Its stats add to execute()'s.
    void drawOverlay(PassContext& context, rhi::CommandList& commands,
                     std::span<const SpriteDrawItem> sprites, const CameraData& camera,
                     const FrameTarget& target);

    /// Destroys the bind groups kept for `texture`. Call it before destroying a texture that sprites used.
    void forgetTexture(rhi::TextureHandle texture);
    /// Destroys the pipelines and the pipeline layout kept for `material`. Call it before the material
    /// unloads.
    void forgetMaterial(const Material& material);
    /// The layout of set 3 that sprite materials read the sprite's texture through.
    [[nodiscard]] rhi::BindGroupLayoutHandle drawGroupLayout() const noexcept { return m_drawLayout; }
    /// What the last frame drew.
    [[nodiscard]] const SpritePassStats& stats() const noexcept { return m_stats; }
    /// Whether the pass steps and draws GPU particles (FramePacket::gpuParticles); false if their shaders or
    /// pipelines could not be made, which was logged.
    [[nodiscard]] bool drawsGpuParticles() const noexcept { return m_gpuParticles != nullptr; }
    /// The pipelines created so far for the materials of sprites, one per material and target layout.
    [[nodiscard]] usize materialPipelineCount() const noexcept { return m_materialPipelines.size(); }

private:
    struct Pipeline {
        rhi::Format format = rhi::Format::Undefined;
        rhi::Format depthFormat = rhi::Format::Undefined;
        SpriteBlend blend = SpriteBlend::Alpha;
        rhi::GraphicsPipelineHandle pipeline;
    };
    // Which layout and sampler a texture's group has.
    enum class GroupKind : u8 {
        Sprite,  // set 2 of sprite_unlit, the sprite sampler
        Tilemap, // set 2 of sprite_unlit, the tilemap sampler
        Draw,    // set 3 of sprite materials, the sprite sampler
    };
    struct TextureGroup {
        rhi::TextureHandle texture;
        GroupKind kind = GroupKind::Sprite;
        assets::TextureSampling sampling{};
        rhi::BindGroupHandle group;
    };
    // A sampler of a filter and a wrap, shared by every texture sampled so.
    struct Sampler {
        rhi::Filter filter = rhi::Filter::Linear;
        assets::TextureWrap wrap = assets::TextureWrap::Clamp;
        rhi::SamplerHandle sampler;
    };
    struct MaterialPipelineLayout {
        rhi::BindGroupLayoutHandle materialLayout; // may be null
        std::weak_ptr<const void> owner;           // the material's; empty if it is null
        rhi::PipelineLayoutHandle layout;
    };
    // What is bound in the current view, so draws rebind only what changes.
    struct Bound {
        rhi::GraphicsPipelineHandle pipeline;
        rhi::BindGroupHandle group;
        rhi::BindGroupHandle drawGroup;
        rhi::BufferHandle vertices;
        u64 vertexOffset = 0;
        rhi::BufferHandle indices;
        u64 indexOffset = 0;

        // Binds `buffer` from `offset` as vertex buffer 0, unless it is bound.
        void bindVertices(rhi::CommandList& commands, rhi::BufferHandle buffer, u64 offset);
        // Binds `buffer` from `offset` as the index buffer, unless it is bound; one buffer and offset always
        // hold one index type.
        void bindIndices(rhi::CommandList& commands, rhi::BufferHandle buffer, rhi::IndexType type,
                         u64 offset);
    };
    // A mesh of the packet in draw order.
    // A chunk or mesh of the packet and where it goes in the draw order.
    struct OrderedDraw {
        u64 key = 0;  // drawOrderKey() of its layer and depth
        u32 item = 0; // its index in the packet's chunks or meshes
    };
    // What execute() prepared for the views of a frame.
    struct FrameDraws {
        std::span<const SpriteDrawItem> sprites{};
        std::span<const TilemapChunkDrawItem> chunks{};
        std::span<const MeshDrawItem> meshes{};
        std::span<const GpuParticleDrawItem> gpuParticles{};
        // Empty without sprite vertices (no sprites, or allocate() asserted).
        std::span<const SpriteBatch> batches{};
        std::span<const u32> order{};
        // The vertices of the batches, when there are batches.
        UploadRing::Allocation spriteVertices{};
        // The vertices and indices of m_meshOrder's meshes, when there are any.
        UploadRing::Allocation meshVertices{};
        UploadRing::Allocation meshIndices{};
    };

    explicit SpritePass(rhi::Device& device);

    // The pipeline for `blend` into targets like `target`, created on first use; null if creation failed.
    [[nodiscard]] rhi::GraphicsPipelineHandle pipeline(const FrameTarget& target, SpriteBlend blend);
    // Creates the sampler of `filter` and `wrap` and keeps it.
    [[nodiscard]] Result<rhi::SamplerHandle> createSampler(rhi::Filter filter, assets::TextureWrap wrap);
    // The sampler for textures of `kind` sampled as `sampling` (a Default filter is the pass's filter of
    // `kind`), created on first use; null if creation failed.
    [[nodiscard]] rhi::SamplerHandle sampler(GroupKind kind, const assets::TextureSampling& sampling);
    // The group of `texture` of `kind` sampled as `sampling`, created on first use; null if creation failed.
    [[nodiscard]] rhi::BindGroupHandle textureGroup(rhi::TextureHandle texture, GroupKind kind,
                                                    const assets::TextureSampling& sampling);
    // The pipeline layout of sprite materials with the set 2 of `material`, created on first use.
    // Those whose material was built again with another one are destroyed then.
    [[nodiscard]] rhi::PipelineLayoutHandle materialPipelineLayout(const Material& material);
    // What keeps the shaders of `material` from drawing sprites; empty if they can.
    [[nodiscard]] static std::string misfit(const Material& material);
    // The pipeline that draws `material` into `target`; null if it cannot be made.
    [[nodiscard]] rhi::GraphicsPipelineHandle materialPipeline(const FrameTarget& target,
                                                               const Material& material);
    // Binds what a draw with `material` needs; false if it cannot draw.
    [[nodiscard]] bool bindMaterialDraw(rhi::CommandList& commands, Bound& bound, const FrameTarget& target,
                                        const MaterialInstance& material, rhi::TextureHandle texture,
                                        const assets::TextureSampling& sampling, rhi::BufferHandle vertices,
                                        u64 vertexOffset);
    // Binds what a draw needs; false if its pipeline or group could not be created.
    [[nodiscard]] bool bindDraw(rhi::CommandList& commands, Bound& bound, const FrameTarget& target,
                                SpriteBlend blend, rhi::TextureHandle texture,
                                const assets::TextureSampling& sampling, bool tilemap,
                                rhi::BufferHandle vertices, u64 vertexOffset);
    // Uploads the packet's meshes with triangles and orders them into m_meshOrder.
    void prepareMeshes(PassContext& context, FrameDraws& draws);
    // Creates what the normal pass draws with; false, logged, if it cannot (normal maps are then left out).
    [[nodiscard]] bool createNormalPass();
    // Draws the lit batches that a view of `layerMask` draws into the bound normal buffer
    // (docs/architecture/renderer.md#normal-maps), in draw order, inside its render pass.
    void drawNormals(rhi::CommandList& commands, const FrameDraws& draws, u32 layerMask);
    // Draws the batches, chunks and meshes of view `view` into `target`, inside the render pass of its
    // target.
    void drawView(PassContext& context, rhi::CommandList& commands, usize view, const FrameTarget& target,
                  const FrameDraws& draws, bool lit);

    rhi::Device& m_device;
    SpriteBatcher m_batcher;
    rhi::BindGroupLayoutHandle m_frameLayout;
    rhi::BindGroupLayoutHandle m_drawLayout;
    std::vector<MaterialPipelineLayout> m_materialPipelineLayouts;
    PipelineCache m_materialPipelines;
    rhi::ShaderModuleHandle m_vertexShader;
    rhi::ShaderModuleHandle m_fragmentShader;
    rhi::ShaderModuleHandle m_premultipliedShader;
    rhi::BindGroupLayoutHandle m_materialLayout;
    rhi::PipelineLayoutHandle m_pipelineLayout;
    SpritePassConfig m_config;
    std::vector<Sampler> m_samplers;
    rhi::BufferHandle m_indices;
    std::vector<Pipeline> m_pipelines;
    // The normal pass of normal-mapped sprites; null without 2D lighting or when it could not be created.
    rhi::ShaderModuleHandle m_normalVertex;
    rhi::ShaderModuleHandle m_normalFragment;
    rhi::PipelineLayoutHandle m_normalLayout;
    rhi::GraphicsPipelineHandle m_normalPipeline;
    std::unique_ptr<Lighting2D> m_lighting;
    std::unique_ptr<GpuParticleRenderer> m_gpuParticles;
    std::vector<TextureGroup> m_textureGroups;
    // The packet's tilemap chunks with quads, in draw order; reused every frame.
    std::vector<OrderedDraw> m_chunkOrder;
    // The packet's meshes with triangles, in draw order; reused every frame.
    std::vector<OrderedDraw> m_meshOrder;
    // The packet's GPU particle items with a stepped pool, ordered by layer; reused every frame.
    std::vector<u32> m_gpuParticleOrder;
    SpritePassStats m_stats;
};

/// Draws the packet's UI (FramePacket::uiSprites through uiView) into the output, after the composite pass:
/// an overlay pass (Renderer::addOverlayPass()) that draws with the sprite pass's pipelines.
class UiPass final : public RenderPass {
public:
    /// `sprites` must outlive the pass.
    explicit UiPass(SpritePass& sprites) noexcept
        : m_sprites(sprites) {}

    [[nodiscard]] std::string_view name() const override { return "UI"; }
    void declare(PassBuilder& builder) override;
    void execute(PassContext& context, rhi::CommandList& commands) override;

private:
    SpritePass& m_sprites;
};

} // namespace teserra::renderer
