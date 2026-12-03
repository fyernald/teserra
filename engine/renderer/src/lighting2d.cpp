#include "lighting2d.hpp"

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>

#include <teserra_renderer/shaders.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

namespace teserra::renderer {

namespace {

// The light buffer's instances are the packet's lights as they are: light2d.vert reads position and radius,
// then color and falloff.
static_assert(sizeof(LightDrawItem) == 32);
static_assert(offsetof(LightDrawItem, radius) == 12 && offsetof(LightDrawItem, color) == 16 &&
              offsetof(LightDrawItem, falloff) == 28);

constexpr rhi::Format kLightFormat = rhi::Format::Rgba16Float;
constexpr u64 kInstanceAlignment = 4;
constexpr u32 kVerticesPerLight = 6; // light2d.vert's two triangles

constexpr std::array<rhi::VertexAttribute, 2> kLightAttributes{{
    {.location = 0, .format = rhi::VertexFormat::Float4, .offset = 0},
    {.location = 1, .format = rhi::VertexFormat::Float4, .offset = 16},
}};
constexpr rhi::VertexBufferLayout kLightBuffer{.stride = sizeof(LightDrawItem),
                                               .stepRate = rhi::VertexStepRate::PerInstance};

} // namespace

Result<std::unique_ptr<Lighting2D>> Lighting2D::create(rhi::Device& device,
                                                       rhi::BindGroupLayoutHandle frameLayout,
                                                       rhi::BindGroupLayoutHandle textureLayout) {
    // The constructor is private, so make_unique cannot reach it.
    std::unique_ptr<Lighting2D> lighting(new Lighting2D(device)); // NOLINT(cppcoreguidelines-owning-memory)
    lighting->m_textureLayout = textureLayout;
    TESERRA_TRY_ASSIGN(lighting->m_lightVertex, device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                                           .blob = shaders::kLight2dVert,
                                                                           .debugName = "light vertex"}));
    TESERRA_TRY_ASSIGN(lighting->m_lightFragment,
                       device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                                  .blob = shaders::kLight2dFrag,
                                                  .debugName = "light fragment"}));
    TESERRA_TRY_ASSIGN(lighting->m_applyVertex,
                       device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                  .blob = shaders::kCompositeVert,
                                                  .debugName = "light apply vertex"}));
    TESERRA_TRY_ASSIGN(lighting->m_applyFragment,
                       device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                                  .blob = shaders::kLightApplyFrag,
                                                  .debugName = "light apply fragment"}));
    const std::array lightGroups{frameLayout};
    TESERRA_TRY_ASSIGN(lighting->m_lightLayout,
                       device.createPipelineLayout({.groups = lightGroups, .debugName = "Lights"}));
    const std::array applyGroups{rhi::BindGroupLayoutHandle{}, rhi::BindGroupLayoutHandle{}, textureLayout};
    TESERRA_TRY_ASSIGN(lighting->m_applyLayout,
                       device.createPipelineLayout({.groups = applyGroups, .debugName = "Light apply"}));
    // Linear: the buffer is smaller than the view.
    TESERRA_TRY_ASSIGN(lighting->m_sampler, device.createSampler({.minFilter = rhi::Filter::Linear,
                                                                  .magFilter = rhi::Filter::Linear,
                                                                  .mipmapMode = rhi::MipmapMode::Nearest,
                                                                  .debugName = "Light buffer"}));
    TESERRA_TRY_ASSIGN(
        lighting->m_lightPipeline,
        device.createGraphicsPipeline({.vertexShader = lighting->m_lightVertex,
                                       .fragmentShader = lighting->m_lightFragment,
                                       .layout = lighting->m_lightLayout,
                                       .vertexBuffers = std::span(&kLightBuffer, 1),
                                       .vertexAttributes = kLightAttributes,
                                       .colorBlend = {rhi::BlendState{.enabled = true,
                                                                      .srcColor = rhi::BlendFactor::One,
                                                                      .dstColor = rhi::BlendFactor::One,
                                                                      .srcAlpha = rhi::BlendFactor::One,
                                                                      .dstAlpha = rhi::BlendFactor::One}},
                                       .targets = {.colorFormats = {kLightFormat}},
                                       .debugName = "light2d"}));
    return lighting;
}

Lighting2D::~Lighting2D() {
    for (Buffer& each : m_buffers) {
        destroy(each);
    }
    for (const ApplyPipeline& each : m_applyPipelines) {
        m_device.destroy(each.pipeline);
    }
    m_device.destroy(m_lightPipeline);
    m_device.destroy(m_sampler);
    m_device.destroy(m_applyLayout);
    m_device.destroy(m_lightLayout);
    m_device.destroy(m_applyFragment);
    m_device.destroy(m_applyVertex);
    m_device.destroy(m_lightFragment);
    m_device.destroy(m_lightVertex);
}

void Lighting2D::destroy(Buffer& each) {
    m_device.destroy(each.group);
    m_device.destroy(each.texture);
    each = {};
}

Lighting2D::Buffer& Lighting2D::buffer(usize view, UVec2 size) {
    if (view >= m_buffers.size()) {
        m_buffers.resize(view + 1);
    }
    Buffer& each = m_buffers[view];
    if (each.size == size && !each.texture.isNull()) {
        return each;
    }
    destroy(each);
    each.size = size;
    Result<rhi::TextureHandle> texture =
        m_device.createTexture({.format = kLightFormat,
                                .width = size.x,
                                .height = size.y,
                                .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled,
                                .debugName = "Light buffer"});
    if (!texture) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a {}x{} light buffer: {}", size.x, size.y,
                          texture.error());
        return each;
    }
    each.texture = *texture;
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = each.texture, .sampler = m_sampler}};
    Result<rhi::BindGroupHandle> group = m_device.createBindGroup(
        {.layout = m_textureLayout, .entries = entries, .debugName = "Light buffer"});
    if (group) {
        each.group = *group;
    } else {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the light buffer's group: {}",
                          group.error());
    }
    return each;
}

void Lighting2D::prepare(UploadRing& uploads, std::span<const LightDrawItem> lights) {
    m_instances.reset();
    m_lightCount = 0;
    if (lights.empty()) {
        return;
    }
    const std::optional<UploadRing::Allocation> memory =
        uploads.allocate(lights.size_bytes(), kInstanceAlignment);
    if (!memory) {
        return; // allocate() asserted
    }
    std::memcpy(memory->memory.data(), lights.data(), lights.size_bytes());
    m_instances = memory;
    m_lightCount = static_cast<u32>(lights.size());
}

void Lighting2D::renderBuffer(PassContext& context, rhi::CommandList& commands, usize view, UVec2 size,
                              const Color& ambient) {
    const Buffer& target = buffer(view, size);
    if (target.texture.isNull()) {
        return;
    }
    commands.beginRenderPass({.colorAttachments = {{.texture = target.texture,
                                                    .loadOp = rhi::LoadOp::Clear,
                                                    .storeOp = rhi::StoreOp::Store,
                                                    .clearColor = {ambient.r, ambient.g, ambient.b, 1.0F}}}});
    if (m_instances) {
        commands.setViewport(
            {.x = 0.0F, .y = 0.0F, .width = static_cast<f32>(size.x), .height = static_cast<f32>(size.y)});
        commands.setScissor({.x = 0, .y = 0, .width = size.x, .height = size.y});
        commands.bindPipeline(m_lightPipeline);
        context.bindView(commands, view);
        commands.bindVertexBuffer(0, m_instances->buffer, m_instances->offset);
        commands.draw({.vertexCount = kVerticesPerLight, .instanceCount = m_lightCount});
    }
    commands.endRenderPass();
}

rhi::GraphicsPipelineHandle Lighting2D::applyPipeline(const FrameTarget& target, bool show) {
    const auto found = std::ranges::find_if(m_applyPipelines, [&](const ApplyPipeline& cached) {
        return cached.format == target.format && cached.depthFormat == target.depthFormat &&
               cached.show == show;
    });
    if (found != m_applyPipelines.end()) {
        return found->pipeline;
    }
    // destination * light, keeping the destination's alpha; showing the buffer replaces instead.
    const rhi::BlendState multiply{.enabled = true,
                                   .srcColor = rhi::BlendFactor::DstColor,
                                   .dstColor = rhi::BlendFactor::Zero,
                                   .srcAlpha = rhi::BlendFactor::Zero,
                                   .dstAlpha = rhi::BlendFactor::One};
    Result<rhi::GraphicsPipelineHandle> created =
        m_device.createGraphicsPipeline({.vertexShader = m_applyVertex,
                                         .fragmentShader = m_applyFragment,
                                         .layout = m_applyLayout,
                                         .colorBlend = {show ? rhi::BlendState{} : multiply},
                                         .targets = target.layout(),
                                         .debugName = "light apply"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the light apply pipeline: {}",
                          created.error());
    }
    const rhi::GraphicsPipelineHandle handle = created.value_or(rhi::GraphicsPipelineHandle{});
    m_applyPipelines.push_back(
        {.format = target.format, .depthFormat = target.depthFormat, .show = show, .pipeline = handle});
    return handle;
}

void Lighting2D::apply(rhi::CommandList& commands, usize view, const FrameTarget& target, bool show) {
    if (view >= m_buffers.size() || m_buffers[view].group.isNull()) {
        return;
    }
    const rhi::GraphicsPipelineHandle pipeline = applyPipeline(target, show);
    if (pipeline.isNull()) {
        return;
    }
    commands.pushDebugGroup("Light apply");
    commands.bindPipeline(pipeline);
    commands.bindGroup(rhi::kMaterialGroup, m_buffers[view].group);
    commands.draw({.vertexCount = 3});
    commands.popDebugGroup();
}

} // namespace teserra::renderer
