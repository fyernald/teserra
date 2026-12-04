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
constexpr u32 kVerticesPerGrid = 6;  // light_apply_pixel.vert's two triangles

// light2d_pixel.frag's push constants.
struct LightSteps {
    f32 cellsPerUnit = 0.0F;
    f32 bands = 0.0F;
    f32 dither = 0.0F;
};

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
    TESERRA_TRY_ASSIGN(lighting->m_lightPipeline,
                       lighting->lightPipeline(lighting->m_lightVertex, lighting->m_lightFragment,
                                               lighting->m_lightLayout, "light2d"));

    TESERRA_TRY_ASSIGN(lighting->m_pixelLightVertex,
                       device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                  .blob = shaders::kLight2dPixelVert,
                                                  .debugName = "pixel light vertex"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelLightFragment,
                       device.createShaderModule({.stage = rhi::ShaderStage::Fragment,
                                                  .blob = shaders::kLight2dPixelFrag,
                                                  .debugName = "pixel light fragment"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelApplyVertex,
                       device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                  .blob = shaders::kLightApplyPixelVert,
                                                  .debugName = "pixel light apply vertex"}));
    TESERRA_TRY_ASSIGN(
        lighting->m_pixelLightLayout,
        device.createPipelineLayout(
            {.groups = lightGroups,
             .pushConstants = {.size = sizeof(LightSteps), .visibility = rhi::ShaderStage::Fragment},
             .debugName = "Pixel lights"}));
    const std::array pixelApplyGroups{frameLayout, rhi::BindGroupLayoutHandle{}, textureLayout};
    TESERRA_TRY_ASSIGN(lighting->m_pixelApplyLayout,
                       device.createPipelineLayout(
                           {.groups = pixelApplyGroups,
                            .pushConstants = {.size = sizeof(Vec4), .visibility = rhi::ShaderStage::Vertex},
                            .debugName = "Pixel light apply"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelSampler, device.createSampler({.minFilter = rhi::Filter::Nearest,
                                                                       .magFilter = rhi::Filter::Nearest,
                                                                       .mipmapMode = rhi::MipmapMode::Nearest,
                                                                       .debugName = "Pixel light buffer"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelLightPipeline,
                       lighting->lightPipeline(lighting->m_pixelLightVertex, lighting->m_pixelLightFragment,
                                               lighting->m_pixelLightLayout, "light2d pixel"));
    return lighting;
}

Result<rhi::GraphicsPipelineHandle> Lighting2D::lightPipeline(rhi::ShaderModuleHandle vertex,
                                                              rhi::ShaderModuleHandle fragment,
                                                              rhi::PipelineLayoutHandle layout,
                                                              const char* name) {
    // Every light adds to the buffer.
    return m_device.createGraphicsPipeline(
        {.vertexShader = vertex,
         .fragmentShader = fragment,
         .layout = layout,
         .vertexBuffers = std::span(&kLightBuffer, 1),
         .vertexAttributes = kLightAttributes,
         .colorBlend = {rhi::BlendState{.enabled = true,
                                        .srcColor = rhi::BlendFactor::One,
                                        .dstColor = rhi::BlendFactor::One,
                                        .srcAlpha = rhi::BlendFactor::One,
                                        .dstAlpha = rhi::BlendFactor::One}},
         .targets = {.colorFormats = {kLightFormat}},
         .debugName = name});
}

Lighting2D::~Lighting2D() {
    for (Buffer& each : m_buffers) {
        destroy(each);
    }
    for (const ApplyPipeline& each : m_applyPipelines) {
        m_device.destroy(each.pipeline);
    }
    m_device.destroy(m_pixelLightPipeline);
    m_device.destroy(m_pixelSampler);
    m_device.destroy(m_pixelApplyLayout);
    m_device.destroy(m_pixelLightLayout);
    m_device.destroy(m_pixelApplyVertex);
    m_device.destroy(m_pixelLightFragment);
    m_device.destroy(m_pixelLightVertex);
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

Lighting2D::Buffer& Lighting2D::buffer(usize view, UVec2 size, bool pixelated) {
    if (view >= m_buffers.size()) {
        m_buffers.resize(view + 1);
    }
    Buffer& each = m_buffers[view];
    if (each.size == size && each.pixelated == pixelated && !each.texture.isNull()) {
        return each;
    }
    destroy(each);
    each.size = size;
    each.pixelated = pixelated;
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
    const std::array entries{rhi::BindGroupEntry{
        .binding = 0, .texture = each.texture, .sampler = pixelated ? m_pixelSampler : m_sampler}};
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
    Buffer& target = buffer(view, size, false);
    if (target.texture.isNull()) {
        return;
    }
    target.grid.reset();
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

void Lighting2D::renderPixelBuffer(PassContext& context, rhi::CommandList& commands, usize view,
                                   const LightGrid& grid, const Color& ambient, u32 bands, bool dither) {
    Buffer& target = buffer(view, grid.size, true);
    if (target.texture.isNull()) {
        return;
    }
    target.grid = grid;
    commands.beginRenderPass({.colorAttachments = {{.texture = target.texture,
                                                    .loadOp = rhi::LoadOp::Clear,
                                                    .storeOp = rhi::StoreOp::Store,
                                                    .clearColor = {ambient.r, ambient.g, ambient.b, 1.0F}}}});
    if (m_instances) {
        commands.setViewport({.x = 0.0F,
                              .y = 0.0F,
                              .width = static_cast<f32>(grid.size.x),
                              .height = static_cast<f32>(grid.size.y)});
        commands.setScissor({.x = 0, .y = 0, .width = grid.size.x, .height = grid.size.y});
        commands.bindPipeline(m_pixelLightPipeline);
        // A camera of its own: straight down on exactly what the grid covers, one texel a cell.
        const Vec2 max = grid.max();
        CameraData camera;
        camera.projection = math::orthographic(grid.min.x, max.x, grid.min.y, max.y, -1.0F, 1.0F);
        camera.viewProjection = camera.projection;
        camera.inverseViewProjection = math::inverse(camera.projection);
        camera.viewportSize = Vec2{grid.size};
        camera.time = context.views()[view].camera.time;
        context.bindCamera(commands, camera);
        commands.pushConstants(LightSteps{.cellsPerUnit = 1.0F / grid.cell,
                                          .bands = static_cast<f32>(bands),
                                          .dither = dither ? 1.0F : 0.0F});
        commands.bindVertexBuffer(0, m_instances->buffer, m_instances->offset);
        commands.draw({.vertexCount = kVerticesPerLight, .instanceCount = m_lightCount});
    }
    commands.endRenderPass();
}

rhi::GraphicsPipelineHandle Lighting2D::applyPipeline(const FrameTarget& target, bool show, bool pixelated) {
    const auto found = std::ranges::find_if(m_applyPipelines, [&](const ApplyPipeline& cached) {
        return cached.format == target.format && cached.depthFormat == target.depthFormat &&
               cached.show == show && cached.pixelated == pixelated;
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
        m_device.createGraphicsPipeline({.vertexShader = pixelated ? m_pixelApplyVertex : m_applyVertex,
                                         .fragmentShader = m_applyFragment,
                                         .layout = pixelated ? m_pixelApplyLayout : m_applyLayout,
                                         .colorBlend = {show ? rhi::BlendState{} : multiply},
                                         .targets = target.layout(),
                                         .debugName = "light apply"});
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the light apply pipeline: {}",
                          created.error());
    }
    const rhi::GraphicsPipelineHandle handle = created.value_or(rhi::GraphicsPipelineHandle{});
    m_applyPipelines.push_back({.format = target.format,
                                .depthFormat = target.depthFormat,
                                .show = show,
                                .pixelated = pixelated,
                                .pipeline = handle});
    return handle;
}

void Lighting2D::apply(PassContext& context, rhi::CommandList& commands, usize view,
                       const FrameTarget& target, bool show) {
    if (view >= m_buffers.size() || m_buffers[view].group.isNull()) {
        return;
    }
    const Buffer& each = m_buffers[view];
    const rhi::GraphicsPipelineHandle pipeline = applyPipeline(target, show, each.grid.has_value());
    if (pipeline.isNull()) {
        return;
    }
    commands.pushDebugGroup("Light apply");
    commands.bindPipeline(pipeline);
    u32 vertices = 3; // composite.vert's triangle over the viewport
    if (each.grid) {
        context.bindView(commands, view);
        const Vec2 max = each.grid->max();
        commands.pushConstants(Vec4{each.grid->min.x, each.grid->min.y, max.x, max.y});
        vertices = kVerticesPerGrid;
    }
    commands.bindGroup(rhi::kMaterialGroup, each.group);
    commands.draw({.vertexCount = vertices});
    commands.popDebugGroup();
}

} // namespace teserra::renderer
