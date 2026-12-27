#include <teserra/renderer/sprite_pass.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/renderer/upload_ring.hpp>
#include <teserra/rhi/binding.hpp>
#include <teserra/rhi/buffer.hpp>
#include <teserra/rhi/command_args.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/render_pass.hpp>
#include <teserra/rhi/shader.hpp>

#include "gpu_particle_renderer.hpp"
#include "lighting2d.hpp"
#include "sprite_blend.hpp"
#include <teserra_renderer/shaders.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace teserra::renderer {

namespace {

// The two triangles of a sprite quad, counter-clockwise for the corner order of
// SpriteBatcher::writeVertices().
constexpr std::array<u16, 6> kQuadCorners{0, 1, 2, 0, 2, 3};

// Vertex memory is bound as a vertex buffer; 16 bytes covers every vertex format's alignment.
constexpr u64 kVertexAlignment = 16;

// The view's area of a target in pixels; the viewport rectangle is normalized.
rhi::Viewport viewportOf(const RenderView& view, UVec2 targetSize) noexcept {
    const Vec2 size{static_cast<f32>(targetSize.x), static_cast<f32>(targetSize.y)};
    const Vec2 position = view.viewport.position * size;
    const Vec2 extent = view.viewport.size * size;
    return {.x = position.x, .y = position.y, .width = extent.x, .height = extent.y};
}

// The RHI's name for `wrap`.
[[nodiscard]] constexpr rhi::AddressMode addressMode(assets::TextureWrap wrap) noexcept {
    switch (wrap) {
        case assets::TextureWrap::Repeat:
            return rhi::AddressMode::Repeat;
        case assets::TextureWrap::Mirror:
            return rhi::AddressMode::MirroredRepeat;
        case assets::TextureWrap::Clamp:
            break;
    }
    return rhi::AddressMode::ClampToEdge;
}

} // namespace

void SpritePass::Bound::bindVertices(rhi::CommandList& commands, rhi::BufferHandle buffer, u64 offset) {
    if (buffer != vertices || offset != vertexOffset) {
        commands.bindVertexBuffer(0, buffer, offset);
        vertices = buffer;
        vertexOffset = offset;
    }
}

void SpritePass::Bound::bindIndices(rhi::CommandList& commands, rhi::BufferHandle buffer, rhi::IndexType type,
                                    u64 offset) {
    if (buffer != indices || offset != indexOffset) {
        commands.bindIndexBuffer(buffer, type, offset);
        indices = buffer;
        indexOffset = offset;
    }
}

Result<std::unique_ptr<SpritePass>> SpritePass::create(rhi::Device& device,
                                                       rhi::BindGroupLayoutHandle frameLayout,
                                                       const SpritePassConfig& config) {
    // The constructor is private, so make_unique cannot reach it.
    std::unique_ptr<SpritePass> pass(new SpritePass(device)); // NOLINT(cppcoreguidelines-owning-memory)

    TESERRA_TRY_ASSIGN(pass->m_vertexShader, device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                                        .blob = shaders::kSpriteUnlitVert,
                                                                        .debugName = "sprite_unlit vertex"}));
    TESERRA_TRY_ASSIGN(pass->m_fragmentShader,
                       device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                                  .blob = shaders::kSpriteUnlitFrag,
                                                  .debugName = "sprite_unlit fragment"}));
    TESERRA_TRY_ASSIGN(pass->m_premultipliedShader,
                       device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                                  .blob = shaders::kSpriteUnlitPremultipliedFrag,
                                                  .debugName = "sprite_unlit premultiplied fragment"}));
    constexpr std::array kMaterialEntries{rhi::BindGroupLayoutEntry{
        .binding = 0, .type = rhi::BindingType::SampledTexture, .visibility = rhi::ShaderStage::Fragment}};
    TESERRA_TRY_ASSIGN(
        pass->m_materialLayout,
        device.createBindGroupLayout({.entries = kMaterialEntries, .debugName = "Sprite material"}));
    // Sprite materials read the sprite's texture at set 3; the layout is the same entry.
    TESERRA_TRY_ASSIGN(pass->m_drawLayout, device.createBindGroupLayout(
                                               {.entries = kMaterialEntries, .debugName = "Sprite texture"}));
    pass->m_frameLayout = frameLayout;
    // 2D lighting is optional: without it the frame is drawn unlit, never not at all.
    if (Result<std::unique_ptr<Lighting2D>> lighting =
            Lighting2D::create(device, frameLayout, pass->m_materialLayout)) {
        pass->m_lighting = std::move(*lighting);
        // Normal maps are optional within it: without their pass, normal-mapped sprites light as flat ones.
        if (!pass->createNormalPass()) {
            TESERRA_LOG_ERROR(LogCategory::Renderer, "Normal-mapped sprites light as flat ones");
        }
    } else {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "2D lighting is off: {}", lighting.error());
    }
    // So are GPU particles: without them their items are left out, and the rest still draws.
    if (Result<std::unique_ptr<GpuParticleRenderer>> particles =
            GpuParticleRenderer::create(device, frameLayout, pass->m_materialLayout)) {
        pass->m_gpuParticles = std::move(*particles);
    } else {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "GPU particles are off: {}", particles.error());
    }
    const std::array groups{frameLayout, rhi::BindGroupLayoutHandle{}, pass->m_materialLayout};
    TESERRA_TRY_ASSIGN(pass->m_pipelineLayout,
                       device.createPipelineLayout({.groups = groups, .debugName = "Sprites"}));
    // The samplers of textures that keep the pass's filters; others are made when a texture asks for them.
    pass->m_config = config;
    TESERRA_TRY(pass->createSampler(config.filter, assets::TextureWrap::Clamp));
    if (config.tilemapFilter != config.filter) {
        TESERRA_TRY(pass->createSampler(config.tilemapFilter, assets::TextureWrap::Clamp));
    }

    // The quad pattern of every sprite a batch may hold; draws pick theirs with a vertex offset.
    std::vector<u16> indices;
    indices.reserve(usize{kMaxSpritesPerBatch} * 6);
    for (u32 sprite = 0; sprite < kMaxSpritesPerBatch; ++sprite) {
        const auto first = static_cast<u16>(sprite * 4);
        for (const u16 corner : kQuadCorners) {
            indices.push_back(static_cast<u16>(first + corner));
        }
    }
    TESERRA_TRY_ASSIGN(pass->m_indices,
                       device.createBuffer({.sizeInBytes = indices.size() * sizeof(u16),
                                            .usage = rhi::BufferUsage::Index | rhi::BufferUsage::CopyDst,
                                            .debugName = "Sprite quad indices"}));
    device.writeBuffer(pass->m_indices, 0, std::as_bytes(std::span(indices)));
    return pass;
}

SpritePass::SpritePass(rhi::Device& device)
    : m_device(device), m_materialPipelines(device) {
}

SpritePass::~SpritePass() {
    m_lighting.reset(); // before the layouts they use
    m_gpuParticles.reset();
    m_device.destroy(m_normalPipeline);
    m_device.destroy(m_normalLayout);
    m_device.destroy(m_normalFragment);
    m_device.destroy(m_normalVertex);
    for (const TextureGroup& group : m_textureGroups) {
        m_device.destroy(group.group);
    }
    for (const Pipeline& pipeline : m_pipelines) {
        m_device.destroy(pipeline.pipeline);
    }
    m_device.destroy(m_indices);
    for (const Sampler& sampler : m_samplers) {
        m_device.destroy(sampler.sampler);
    }
    for (const MaterialPipelineLayout& layout : m_materialPipelineLayouts) {
        m_device.destroy(layout.layout);
    }
    m_device.destroy(m_pipelineLayout);
    m_device.destroy(m_drawLayout);
    m_device.destroy(m_materialLayout);
    m_device.destroy(m_fragmentShader);
    m_device.destroy(m_premultipliedShader);
    m_device.destroy(m_vertexShader);
}

void SpritePass::declare(PassBuilder& builder) {
    builder.writes(PassResource::SceneColor);
}

void SpritePass::forgetTexture(rhi::TextureHandle texture) {
    std::erase_if(m_textureGroups, [&](const TextureGroup& group) {
        if (group.texture != texture) {
            return false;
        }
        m_device.destroy(group.group);
        return true;
    });
}

bool SpritePass::createNormalPass() {
    const auto failed = [](const Error& error) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the normal pass: {}", error);
        return false;
    };
    Result<rhi::ShaderModuleHandle> vertex =
        m_device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                     .blob = shaders::kSpriteNormalVert,
                                     .debugName = "sprite_normal vertex"});
    if (!vertex) {
        return failed(vertex.error());
    }
    m_normalVertex = *vertex;
    Result<rhi::ShaderModuleHandle> fragment =
        m_device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                     .blob = shaders::kSpriteNormalFrag,
                                     .debugName = "sprite_normal fragment"});
    if (!fragment) {
        return failed(fragment.error());
    }
    m_normalFragment = *fragment;
    // The sprite's texture at set 2 for its coverage, its normal map at set 3, whether it has one pushed.
    const std::array groups{m_frameLayout, rhi::BindGroupLayoutHandle{}, m_materialLayout, m_drawLayout};
    Result<rhi::PipelineLayoutHandle> layout = m_device.createPipelineLayout(
        {.groups = groups,
         .pushConstants = {.size = sizeof(f32), .visibility = rhi::ShaderStage::Fragment},
         .debugName = "Sprite normals"});
    if (!layout) {
        return failed(layout.error());
    }
    m_normalLayout = *layout;
    // Each sprite replaces what is below it where it covers; nothing blends.
    Result<rhi::GraphicsPipelineHandle> pipeline =
        m_device.createGraphicsPipeline({.vertexShader = m_normalVertex,
                                         .fragmentShader = m_normalFragment,
                                         .layout = m_normalLayout,
                                         .vertexBuffers = std::span(&kSpriteVertexBuffer, 1),
                                         .vertexAttributes = kSpriteVertexAttributes,
                                         .targets = {.colorFormats = {rhi::Format::Rgba8Unorm}},
                                         .debugName = "sprite_normal"});
    if (!pipeline) {
        return failed(pipeline.error());
    }
    m_normalPipeline = *pipeline;
    return true;
}

void SpritePass::drawNormals(rhi::CommandList& commands, const FrameDraws& draws, u32 layerMask) {
    commands.bindPipeline(m_normalPipeline);
    commands.bindVertexBuffer(0, draws.spriteVertices.buffer, draws.spriteVertices.offset);
    commands.bindIndexBuffer(m_indices, rhi::IndexType::Uint16, 0);
    const rhi::BindGroupHandle flat = textureGroup(m_lighting->flatNormals(), GroupKind::Draw, {});
    for (const SpriteBatch& batch : draws.batches) {
        if (batch.emissive || !drawsLayers(layerMask, batch.renderLayers)) {
            continue; // not lit, or not in the view, so not in its light buffer either
        }
        const bool mapped = !batch.normalMap.isNull();
        const rhi::BindGroupHandle coverage = textureGroup(batch.texture, GroupKind::Sprite, batch.sampling);
        // The normal map is laid out like the texture, so it is sampled as the texture is.
        const rhi::BindGroupHandle normals =
            mapped ? textureGroup(batch.normalMap, GroupKind::Draw, batch.sampling) : flat;
        if (coverage.isNull() || normals.isNull()) {
            continue; // logged when creation failed
        }
        commands.bindGroup(rhi::kMaterialGroup, coverage);
        commands.bindGroup(rhi::kDrawGroup, normals);
        commands.pushConstants(mapped ? 1.0F : 0.0F);
        commands.drawIndexed(
            {.indexCount = batch.spriteCount * 6, .vertexOffset = static_cast<i32>(batch.firstSprite * 4)});
    }
}

std::string SpritePass::misfit(const Material& material) {
    const rhi::ShaderReflection& vertex = material.m_vertex.get().reflection();
    const rhi::ShaderReflection& fragment = material.m_fragment.get().reflection();
    for (const rhi::ShaderVertexInput& input : vertex.vertexInputs) {
        const auto found =
            std::ranges::find(kSpriteVertexAttributes, input.location, &rhi::VertexAttribute::location);
        if (found == kSpriteVertexAttributes.end() || input.scalarType != rhi::ShaderScalarType::Float ||
            input.components > rhi::vertexFormatInfo(found->format).componentCount) {
            return std::format("the vertex shader reads '{}' at location {}, which sprites do not have",
                               input.name, input.location);
        }
    }
    for (const auto& [reflection, stage] :
         {std::pair{&vertex, rhi::ShaderStage::Vertex}, std::pair{&fragment, rhi::ShaderStage::Fragment}}) {
        if (reflection->pushConstantSize > 0) {
            return "it reads push constants, which sprites do not have";
        }
        for (const rhi::ShaderBinding& used : reflection->bindings) {
            const bool camera = used.group == rhi::kFrameGroup && used.binding == 0 &&
                                used.type == rhi::BindingType::UniformBuffer;
            const bool spriteTexture = used.group == rhi::kDrawGroup && used.binding == 0 &&
                                       used.type == rhi::BindingType::SampledTexture &&
                                       stage == rhi::ShaderStage::Fragment;
            if (used.group != rhi::kMaterialGroup && !camera && !spriteTexture) {
                return std::format("it uses '{}' at set {}, binding {}, which sprites do not have", used.name,
                                   used.group, used.binding);
            }
        }
    }
    return {};
}

void SpritePass::forgetMaterial(const Material& material) {
    m_materialPipelines.forget(material.vertexShader());
    m_materialPipelines.forget(material.fragmentShader());
}

rhi::PipelineLayoutHandle SpritePass::materialPipelineLayout(const Material& material) {
    const rhi::BindGroupLayoutHandle materialLayout = material.groupLayout();
    const auto found =
        std::ranges::find(m_materialPipelineLayouts, materialLayout, &MaterialPipelineLayout::materialLayout);
    if (found != m_materialPipelineLayouts.end()) {
        return found->layout;
    }
    std::erase_if(m_materialPipelineLayouts, [&](const MaterialPipelineLayout& kept) {
        if (kept.materialLayout.isNull() || !kept.owner.expired()) {
            return false;
        }
        m_device.destroy(kept.layout);
        return true;
    });
    const std::array groups{m_frameLayout, rhi::BindGroupLayoutHandle{}, materialLayout, m_drawLayout};
    Result<rhi::PipelineLayoutHandle> created =
        m_device.createPipelineLayout({.groups = groups, .debugName = "Sprite material"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a sprite material pipeline layout: {}",
                          created.error());
    }
    const rhi::PipelineLayoutHandle handle = created.value_or(rhi::PipelineLayoutHandle{});
    m_materialPipelineLayouts.push_back(
        {.materialLayout = materialLayout, .owner = material.m_groupLayout, .layout = handle});
    return handle;
}

rhi::GraphicsPipelineHandle SpritePass::materialPipeline(const FrameTarget& target,
                                                         const Material& material) {
    const rhi::PipelineLayoutHandle layout = materialPipelineLayout(material);
    if (layout.isNull()) {
        return {};
    }
    return m_materialPipelines.get({.vertexShader = material.vertexShader(),
                                    .fragmentShader = material.fragmentShader(),
                                    .layout = layout,
                                    .state = material.state(),
                                    .vertexLayout = {.buffers = std::span(&kSpriteVertexBuffer, 1),
                                                     .attributes = kSpriteVertexAttributes},
                                    .colorFormat = target.format,
                                    .depthFormat = target.depthFormat},
                                   material);
}

bool SpritePass::bindMaterialDraw(rhi::CommandList& commands, Bound& bound, const FrameTarget& target,
                                  const MaterialInstance& instance, rhi::TextureHandle texture,
                                  const assets::TextureSampling& sampling, rhi::BufferHandle vertices,
                                  u64 vertexOffset) {
    // Reloaded shaders are drawn with once a pipeline of them was made; until then the material can go back.
    Material& material = instance.materialAsset().edit();
    material.followShaders();
    if (material.isUnproven()) {
        // Checked first: a device that validates asserts on what a pipeline cannot have.
        std::string wrong = misfit(material);
        if (wrong.empty() && materialPipeline(target, material).isNull()) {
            wrong = "its pipeline could not be created";
        }
        if (wrong.empty()) {
            material.confirm();
        } else {
            TESERRA_LOG_ERROR(LogCategory::Renderer,
                              "The changed '{}' cannot draw sprites and stays as it was: {}", material.name(),
                              wrong);
            material.restorePrevious();
        }
    }
    const rhi::GraphicsPipelineHandle drawPipeline = materialPipeline(target, material);
    instance.sync();
    if (!material.layout().empty() && instance.group().isNull()) {
        return false; // a texture slot without a texture
    }
    const rhi::BindGroupHandle drawGroup = textureGroup(texture, GroupKind::Draw, sampling);
    if (drawPipeline.isNull() || drawGroup.isNull()) {
        return false; // logged when creation failed
    }
    instance.flush();
    if (drawPipeline != bound.pipeline) {
        commands.bindPipeline(drawPipeline);
        bound.pipeline = drawPipeline;
    }
    if (!instance.group().isNull() && instance.group() != bound.group) {
        commands.bindGroup(rhi::kMaterialGroup, instance.group());
        bound.group = instance.group();
    }
    if (drawGroup != bound.drawGroup) {
        commands.bindGroup(rhi::kDrawGroup, drawGroup);
        bound.drawGroup = drawGroup;
    }
    bound.bindVertices(commands, vertices, vertexOffset);
    return true;
}

rhi::GraphicsPipelineHandle SpritePass::pipeline(const FrameTarget& target, SpriteBlend blend) {
    const auto found = std::ranges::find_if(m_pipelines, [&](const Pipeline& cached) {
        return cached.format == target.format && cached.depthFormat == target.depthFormat &&
               cached.blend == blend;
    });
    if (found != m_pipelines.end()) {
        return found->pipeline;
    }
    Result<rhi::GraphicsPipelineHandle> created = m_device.createGraphicsPipeline({
        .vertexShader = m_vertexShader,
        .fragmentShader = blend == SpriteBlend::Premultiplied ? m_premultipliedShader : m_fragmentShader,
        .layout = m_pipelineLayout,
        .vertexBuffers = std::span(&kSpriteVertexBuffer, 1),
        .vertexAttributes = kSpriteVertexAttributes,
        .colorBlend = {blendState(blend)},
        // Depth test and write stay off (the default): sprites are sorted back to front.
        .targets = target.layout(),
        .debugName = "sprite_unlit",
    });
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the {} sprite pipeline: {}",
                          blendName(blend), created.error());
    } else {
        // Pipelines are created during warm-up, never on the per-sprite path; the log shows when.
        TESERRA_LOG_DEBUG(LogCategory::Renderer, "Created the {} sprite pipeline", blendName(blend));
    }
    const rhi::GraphicsPipelineHandle handle = created.value_or(rhi::GraphicsPipelineHandle{});
    m_pipelines.push_back(
        {.format = target.format, .depthFormat = target.depthFormat, .blend = blend, .pipeline = handle});
    return handle;
}

Result<rhi::SamplerHandle> SpritePass::createSampler(rhi::Filter filter, assets::TextureWrap wrap) {
    const rhi::AddressMode address = addressMode(wrap);
    TESERRA_TRY_ASSIGN(const rhi::SamplerHandle created,
                       m_device.createSampler({.minFilter = filter,
                                               .magFilter = filter,
                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                               .addressU = address,
                                               .addressV = address,
                                               .debugName = "Sprite texture"}));
    m_samplers.push_back({.filter = filter, .wrap = wrap, .sampler = created});
    return created;
}

rhi::SamplerHandle SpritePass::sampler(GroupKind kind, const assets::TextureSampling& sampling) {
    const rhi::Filter filter = [&] {
        switch (sampling.filter) {
            case assets::TextureFilter::Nearest:
                return rhi::Filter::Nearest;
            case assets::TextureFilter::Linear:
                return rhi::Filter::Linear;
            case assets::TextureFilter::Default:
                break;
        }
        return kind == GroupKind::Tilemap ? m_config.tilemapFilter : m_config.filter;
    }();
    const auto found = std::ranges::find_if(
        m_samplers, [&](const Sampler& each) { return each.filter == filter && each.wrap == sampling.wrap; });
    if (found != m_samplers.end()) {
        return found->sampler;
    }
    Result<rhi::SamplerHandle> created = createSampler(filter, sampling.wrap);
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a sprite sampler: {}", created.error());
        return {};
    }
    // Made the first time a texture asks for it, never on the per-sprite path; the log shows when.
    TESERRA_LOG_DEBUG(LogCategory::Renderer, "Created a sprite sampler");
    return *created;
}

rhi::BindGroupHandle SpritePass::textureGroup(rhi::TextureHandle texture, GroupKind kind,
                                              const assets::TextureSampling& sampling) {
    const auto found = std::ranges::find_if(m_textureGroups, [&](const TextureGroup& group) {
        return group.texture == texture && group.kind == kind && group.sampling == sampling;
    });
    if (found != m_textureGroups.end()) {
        return found->group;
    }
    const rhi::SamplerHandle textureSampler = sampler(kind, sampling);
    if (textureSampler.isNull()) {
        return {}; // logged
    }
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = texture, .sampler = textureSampler}};
    Result<rhi::BindGroupHandle> created =
        m_device.createBindGroup({.layout = kind == GroupKind::Draw ? m_drawLayout : m_materialLayout,
                                  .entries = entries,
                                  .debugName = "Sprite texture"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the bind group of sprite texture {}: {}",
                          texture, created.error());
        return {};
    }
    m_textureGroups.push_back({.texture = texture, .kind = kind, .sampling = sampling, .group = *created});
    return *created;
}

bool SpritePass::bindDraw(rhi::CommandList& commands, Bound& bound, const FrameTarget& target,
                          SpriteBlend blend, rhi::TextureHandle texture,
                          const assets::TextureSampling& sampling, bool tilemap, rhi::BufferHandle vertices,
                          u64 vertexOffset) {
    const rhi::GraphicsPipelineHandle drawPipeline = pipeline(target, blend);
    const rhi::BindGroupHandle group =
        textureGroup(texture, tilemap ? GroupKind::Tilemap : GroupKind::Sprite, sampling);
    if (drawPipeline.isNull() || group.isNull()) {
        return false; // logged when creation failed
    }
    if (drawPipeline != bound.pipeline) {
        commands.bindPipeline(drawPipeline);
        bound.pipeline = drawPipeline;
    }
    if (group != bound.group) {
        commands.bindGroup(rhi::kMaterialGroup, group);
        bound.group = group;
    }
    bound.bindVertices(commands, vertices, vertexOffset);
    return true;
}

void SpritePass::prepareMeshes(PassContext& context, FrameDraws& draws) {
    const FramePacket& packet = context.packet();
    // Meshes with triangles in draw order. The index breaks ties, so meshes of the same layer and depth keep
    // the packet's order without std::stable_sort, which may allocate.
    m_meshOrder.clear();
    usize vertexCount = 0;
    usize indexCount = 0;
    for (u32 mesh = 0; mesh < draws.meshes.size(); ++mesh) {
        const MeshDrawItem& item = draws.meshes[mesh];
        const bool inPacket = u64{item.firstVertex} + item.vertexCount <= packet.meshVertices.size() &&
                              u64{item.firstIndex} + item.indexCount <= packet.meshIndices.size();
        TESERRA_ASSERT(inPacket, "Mesh {} reaches past the packet's mesh vertices or indices", mesh);
        if (inPacket && item.indexCount >= 3 && item.vertexCount > 0) {
            m_meshOrder.push_back({.key = drawOrderKey(item.layer, item.sortDepth), .item = mesh});
            vertexCount = std::max(vertexCount, usize{item.firstVertex} + item.vertexCount);
            indexCount = std::max(indexCount, usize{item.firstIndex} + item.indexCount);
        }
    }
    std::ranges::sort(m_meshOrder, {},
                      [](const OrderedDraw& mesh) { return std::pair{mesh.key, mesh.item}; });
    if (m_meshOrder.empty()) {
        return;
    }
    // The vertices and indices up to the last that a mesh uses go up as they are: meshes index them from
    // their first vertex and first index.
    const std::span<const SpriteVertex> vertices = std::span(packet.meshVertices).first(vertexCount);
    const std::span<const u32> indices = std::span(packet.meshIndices).first(indexCount);
    const std::optional<UploadRing::Allocation> vertexMemory =
        context.uploads().allocate(vertices.size_bytes(), kVertexAlignment);
    const std::optional<UploadRing::Allocation> indexMemory =
        context.uploads().allocate(indices.size_bytes(), alignof(u32));
    if (!vertexMemory || !indexMemory) {
        m_meshOrder.clear(); // allocate() asserted
        return;
    }
    draws.meshVertices = *vertexMemory;
    draws.meshIndices = *indexMemory;
    std::ranges::copy(std::as_bytes(vertices), draws.meshVertices.memory.begin());
    std::ranges::copy(std::as_bytes(indices), draws.meshIndices.memory.begin());
    m_stats.meshes = static_cast<u32>(m_meshOrder.size());
}

void SpritePass::execute(PassContext& context, rhi::CommandList& commands) {
    FrameDraws draws{.sprites = context.packet().sprites,
                     .chunks = context.packet().tilemapChunks,
                     .meshes = context.packet().meshes,
                     .gpuParticles = context.packet().gpuParticles};
    const std::span<const RenderView> views = context.views();
    m_stats = {.sprites = static_cast<u32>(draws.sprites.size())};

    // GPU particles step before the first render pass, since a compute pass cannot run inside one; then the
    // items with a pool, by layer, keeping the order of the packet within a layer.
    m_gpuParticleOrder.clear();
    if (m_gpuParticles != nullptr && !draws.gpuParticles.empty()) {
        m_stats.gpuParticlePools = m_gpuParticles->step(context, commands, draws.gpuParticles);
        for (u32 item = 0; item < draws.gpuParticles.size(); ++item) {
            if (draws.gpuParticles[item].pool != nullptr) {
                m_gpuParticleOrder.push_back(item);
            }
        }
        std::ranges::sort(m_gpuParticleOrder, {},
                          [&](u32 item) { return std::pair{draws.gpuParticles[item].layer, item}; });
    }

    const bool lit = m_lighting != nullptr && context.packet().lit();
    m_batcher.prepare(draws.sprites, lit);
    if (!draws.sprites.empty()) {
        // Without sprite vertices (allocate() asserted) the batches are left out; the rest still draws.
        if (const std::optional<UploadRing::Allocation> vertices =
                context.uploads().allocate(m_batcher.vertexBytes(), kVertexAlignment)) {
            m_batcher.writeVertices(draws.sprites, vertices->memory);
            m_stats.batches = static_cast<u32>(m_batcher.batches().size());
            draws.batches = m_batcher.batches();
            draws.order = m_batcher.order();
            draws.spriteVertices = *vertices;
        }
    }
    // Chunks with quads by layer and depth, keeping the order of the packet among chunks of the same ones.
    m_chunkOrder.clear();
    for (u32 chunk = 0; chunk < draws.chunks.size(); ++chunk) {
        const TilemapChunkDrawItem& item = draws.chunks[chunk];
        if (item.quadCount > 0 && !item.vertexBuffer.isNull()) {
            m_chunkOrder.push_back({.key = drawOrderKey(item.layer, item.sortDepth), .item = chunk});
        }
    }
    // The index breaks ties, so the order within a layer stays the packet's without std::stable_sort, which
    // may allocate (libstdc++ does for any size), and a steady-state frame must not.
    std::ranges::sort(m_chunkOrder, {},
                      [](const OrderedDraw& chunk) { return std::pair{chunk.key, chunk.item}; });
    m_stats.tilemapChunks = static_cast<u32>(m_chunkOrder.size());
    prepareMeshes(context, draws);

    const bool anything = !draws.batches.empty() || !m_chunkOrder.empty() || !m_meshOrder.empty() ||
                          !m_gpuParticleOrder.empty();

    // Begins a render pass into `target`; the frame's first pass into it clears it, whichever pass that is.
    const auto beginTarget = [&](const FrameTarget& target, const Color& clear) {
        const rhi::LoadOp load = context.firstLoad(target.texture);
        commands.beginRenderPass({.colorAttachments = {{
                                      .texture = target.texture,
                                      .loadOp = load,
                                      .storeOp = rhi::StoreOp::Store,
                                      .clearColor = {clear.r, clear.g, clear.b, clear.a},
                                  }},
                                  .depthStencil = {.texture = target.depthTexture,
                                                   .depthLoadOp = load,
                                                   .depthStoreOp = rhi::StoreOp::Store}});
    };

    // The light buffers of the scene target's views, before their render pass.
    const FrameTarget& sceneColor = context.target(PassResource::SceneColor);
    if (lit) {
        TESERRA_PROFILE_SCOPE("Lights"); // its part of the frame in the editor's profiler (#1030)
        commands.pushDebugGroup("Lights");
        const FramePacket& lights = context.packet();
        m_stats.lights = static_cast<u32>(lights.lights.size() + lights.lightAreas.size());
        m_lighting->prepare(context.uploads(), lights.lights, lights.lightAreas, lights.lightAreaVertices);
        // Normal maps are drawn only in frames that have them.
        const bool normals =
            !m_normalPipeline.isNull() && std::ranges::any_of(draws.batches, [](const SpriteBatch& batch) {
                return !batch.emissive && !batch.normalMap.isNull();
            });
        for (usize each = 0; each < views.size(); ++each) {
            if (context.viewTarget(each).texture != sceneColor.texture) {
                continue; // camera render targets are not lit
            }
            const FramePacket& packet = context.packet();
            const std::optional<LightGrid> grid =
                pixelLightGrid(views[each].camera, packet.lightPixelsPerUnit);
            const rhi::Viewport area = viewportOf(views[each], sceneColor.size);
            const f32 scale = std::clamp(packet.lightScale, 0.05F, 1.0F);
            const UVec2 size{std::max(static_cast<u32>(area.width * scale), 1U),
                             std::max(static_cast<u32>(area.height * scale), 1U)};
            if (normals && m_lighting->beginNormals(context, commands, each, size, grid)) {
                commands.pushDebugGroup("Normals");
                drawNormals(commands, draws, views[each].layerMask);
                commands.popDebugGroup();
                m_lighting->endNormals(commands);
            }
            if (grid) {
                m_lighting->renderPixelBuffer(context, commands, each, *grid, packet.ambient,
                                              packet.lightBands, packet.lightDither);
            } else {
                m_lighting->renderBuffer(context, commands, each, size, context.packet().ambient);
            }
        }
        commands.popDebugGroup();
    }

    usize view = 0;
    while (view < views.size()) {
        // The views before runEnd render into the same target, in one render pass.
        const FrameTarget& target = context.viewTarget(view);
        usize runEnd = view + 1;
        while (runEnd < views.size() && context.viewTarget(runEnd).texture == target.texture) {
            ++runEnd;
        }
        beginTarget(target, views[view].clearColor);
        for (; view < runEnd; ++view) {
            const bool viewLit = lit && target.texture == sceneColor.texture;
            if (anything || viewLit) {
                drawView(context, commands, view, target, draws, viewLit);
            }
        }
        commands.endRenderPass();
    }
    // The composite pass shows the scene target, so it is cleared even when no view renders into it.
    const FrameTarget& scene = context.target(PassResource::SceneColor);
    if (!context.isCleared(scene.texture)) {
        beginTarget(scene, Color{});
        commands.endRenderPass();
    }
}

void SpritePass::drawOverlay(PassContext& context, rhi::CommandList& commands,
                             std::span<const SpriteDrawItem> sprites, const CameraData& camera,
                             const FrameTarget& target) {
    if (sprites.empty()) {
        return;
    }
    m_batcher.prepare(sprites);
    const std::optional<UploadRing::Allocation> vertices =
        context.uploads().allocate(m_batcher.vertexBytes(), kVertexAlignment);
    if (!vertices) {
        return; // allocate() asserted
    }
    m_batcher.writeVertices(sprites, vertices->memory);
    m_stats.uiSprites = static_cast<u32>(sprites.size());

    commands.beginRenderPass(
        {.colorAttachments = {
             {.texture = target.texture, .loadOp = rhi::LoadOp::Load, .storeOp = rhi::StoreOp::Store}}});
    const auto width = static_cast<f32>(target.size.x);
    const auto height = static_cast<f32>(target.size.y);
    commands.setViewport({.x = 0.0F, .y = 0.0F, .width = width, .height = height});
    commands.setScissor({.x = 0, .y = 0, .width = target.size.x, .height = target.size.y});
    context.bindCamera(commands, camera);
    commands.bindIndexBuffer(m_indices, rhi::IndexType::Uint16);
    Bound bound;
    for (const SpriteBatch& batch : m_batcher.batches()) {
        const bool ready = batch.texture != target.texture &&
                           (batch.material != nullptr
                                ? bindMaterialDraw(commands, bound, target, *batch.material, batch.texture,
                                                   batch.sampling, vertices->buffer, vertices->offset)
                                : bindDraw(commands, bound, target, batch.blend, batch.texture,
                                           batch.sampling, false, vertices->buffer, vertices->offset));
        if (ready) {
            commands.drawIndexed({.indexCount = batch.spriteCount * 6,
                                  .vertexOffset = static_cast<i32>(batch.firstSprite * 4)});
            ++m_stats.drawCalls;
        }
    }
    commands.endRenderPass();
}

void UiPass::declare(PassBuilder& builder) {
    builder.writes(PassResource::Output);
}

void UiPass::execute(PassContext& context, rhi::CommandList& commands) {
    const FramePacket& packet = context.packet();
    if (packet.uiView && !packet.uiSprites.empty()) {
        m_sprites.drawOverlay(context, commands, packet.uiSprites, packet.uiView->camera,
                              context.target(PassResource::Output));
    }
}

void SpritePass::drawView(PassContext& context, rhi::CommandList& commands, usize view,
                          const FrameTarget& target, const FrameDraws& draws, bool lit) {
    const rhi::Viewport area = viewportOf(context.views()[view], target.size);
    commands.setViewport(area);
    commands.setScissor({.x = static_cast<u32>(std::max(area.x, 0.0F)),
                         .y = static_cast<u32>(std::max(area.y, 0.0F)),
                         .width = static_cast<u32>(area.width),
                         .height = static_cast<u32>(area.height)});
    context.bindView(commands, view);
    Bound boundState;
    // What is on none of the view's render layers is skipped; the order of the rest stays.
    const u32 layerMask = context.views()[view].layerMask;

    // Chunks, meshes and GPU particles go between the sprites: the next ones not drawn yet.
    usize nextChunk = 0;
    usize nextMesh = 0;
    usize nextParticles = 0;
    const auto chunkPending = [&](u64 key) {
        return nextChunk < m_chunkOrder.size() && m_chunkOrder[nextChunk].key <= key;
    };
    const auto meshPending = [&](u64 key) {
        return nextMesh < m_meshOrder.size() && m_meshOrder[nextMesh].key <= key;
    };
    // GPU particles draw after everything of their layer: before what is drawn of a higher one.
    const auto particlesLayer = [&] { return draws.gpuParticles[m_gpuParticleOrder[nextParticles]].layer; };
    const auto particlesPending = [&](i32 layer) {
        return nextParticles < m_gpuParticleOrder.size() && particlesLayer() < layer;
    };
    // Whether a chunk, a mesh or GPU particles go before `sprite`.
    const auto pendingBefore = [&](const SpriteDrawItem& sprite) {
        const u64 key = drawOrderKey(sprite.layer, sprite.sortDepth);
        return chunkPending(key) || particlesPending(sprite.layer) || meshPending(key);
    };
    const auto drawChunk = [&](const TilemapChunkDrawItem& chunk) {
        if (drawsLayers(layerMask, chunk.renderLayers) && chunk.texture != target.texture &&
            bindDraw(commands, boundState, target, chunk.blend, chunk.texture, chunk.sampling, true,
                     chunk.vertexBuffer, 0)) {
            boundState.bindIndices(commands, m_indices, rhi::IndexType::Uint16, 0);
            commands.drawIndexed({.indexCount = chunk.quadCount * 6, .firstIndex = chunk.firstQuad * 6});
            ++m_stats.drawCalls;
        }
    };
    const auto drawMesh = [&](const MeshDrawItem& mesh) {
        if (drawsLayers(layerMask, mesh.renderLayers) && mesh.texture != target.texture &&
            bindDraw(commands, boundState, target, mesh.blend, mesh.texture, mesh.sampling, false,
                     draws.meshVertices.buffer, draws.meshVertices.offset)) {
            boundState.bindIndices(commands, draws.meshIndices.buffer, rhi::IndexType::Uint32,
                                   draws.meshIndices.offset);
            commands.drawIndexed({.indexCount = mesh.indexCount,
                                  .firstIndex = mesh.firstIndex,
                                  .vertexOffset = static_cast<i32>(mesh.firstVertex)});
            ++m_stats.drawCalls;
        }
    };
    const auto drawParticles = [&](const GpuParticleDrawItem& item) {
        if (item.texture == target.texture || !drawsLayers(layerMask, item.renderLayers)) {
            return;
        }
        if (m_gpuParticles->draw(commands, target, item,
                                 textureGroup(item.texture, GroupKind::Sprite, item.sampling))) {
            // Its pipeline layout has a set 1 of its own, so later draws bind everything again.
            boundState = {};
            ++m_stats.drawCalls;
        }
    };
    // Draws the chunks, meshes and GPU particles not drawn yet that go before a sprite of `layer` and draw
    // order `key`, in their own order: a chunk goes before the meshes of its layer and depth, and GPU
    // particles after both.
    const auto drawPendingUpTo = [&](i32 layer, u64 key) {
        while (true) {
            const bool chunk = chunkPending(key);
            const bool mesh = meshPending(key);
            if (particlesPending(layer) &&
                (!chunk || particlesLayer() < draws.chunks[m_chunkOrder[nextChunk].item].layer) &&
                (!mesh || particlesLayer() < draws.meshes[m_meshOrder[nextMesh].item].layer)) {
                drawParticles(draws.gpuParticles[m_gpuParticleOrder[nextParticles++]]);
            } else if (chunk && (!mesh || m_chunkOrder[nextChunk].key <= m_meshOrder[nextMesh].key)) {
                drawChunk(draws.chunks[m_chunkOrder[nextChunk++].item]);
            } else if (mesh) {
                drawMesh(draws.meshes[m_meshOrder[nextMesh++].item]);
            } else {
                return;
            }
        }
    };
    const auto drawAllPending = [&] {
        drawPendingUpTo(std::numeric_limits<i32>::max(), std::numeric_limits<u64>::max());
    };
    // A lit view: what is lit, then the light buffer over it, then the emissive sprites.
    bool applied = false;
    const auto applyLights = [&] {
        drawAllPending();
        m_lighting->apply(context, commands, view, target, context.packet().showLightBuffer);
        boundState = {};
        context.bindView(commands, view);
        applied = true;
    };
    for (const SpriteBatch& batch : draws.batches) {
        if (lit && batch.emissive && !applied) {
            applyLights();
        }
        if (!drawsLayers(layerMask, batch.renderLayers)) {
            continue; // the chunks and meshes before its sprites draw before the next batch's
        }
        u32 first = batch.firstSprite;
        const u32 end = batch.firstSprite + batch.spriteCount;
        while (first < end) {
            const SpriteDrawItem& firstSprite = draws.sprites[draws.order[first]];
            drawPendingUpTo(firstSprite.layer, drawOrderKey(firstSprite.layer, firstSprite.sortDepth));
            // The sprites before the next chunk or mesh draw together; without any left, the whole rest.
            const bool pending = nextChunk < m_chunkOrder.size() || nextMesh < m_meshOrder.size() ||
                                 nextParticles < m_gpuParticleOrder.size();
            u32 last = pending ? first + 1 : end;
            while (last < end && !pendingBefore(draws.sprites[draws.order[last]])) {
                ++last;
            }
            // A sprite showing the target being drawn (a minimap seen by its own camera) is left out of it:
            // a texture cannot be sampled while it is rendered into.
            const UploadRing::Allocation& vertices = draws.spriteVertices;
            const bool bound =
                batch.texture != target.texture &&
                (batch.material != nullptr
                     ? bindMaterialDraw(commands, boundState, target, *batch.material, batch.texture,
                                        batch.sampling, vertices.buffer, vertices.offset)
                     : bindDraw(commands, boundState, target, batch.blend, batch.texture, batch.sampling,
                                false, vertices.buffer, vertices.offset));
            if (bound) {
                boundState.bindIndices(commands, m_indices, rhi::IndexType::Uint16, 0);
                commands.drawIndexed(
                    {.indexCount = (last - first) * 6, .vertexOffset = static_cast<i32>(first * 4)});
                ++m_stats.drawCalls;
            }
            first = last;
        }
    }
    if (lit && !applied) {
        applyLights();
    }
    drawAllPending();
}

} // namespace teserra::renderer
