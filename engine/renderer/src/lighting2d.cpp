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
static_assert(sizeof(LightDrawItem) == 48);
static_assert(offsetof(LightDrawItem, radius) == 12 && offsetof(LightDrawItem, color) == 16 &&
              offsetof(LightDrawItem, falloff) == 28 && offsetof(LightDrawItem, height) == 32);

constexpr rhi::Format kLightFormat = rhi::Format::Rgba16Float;
// The normal buffer: the normal in 0..1 in rgb, and in alpha whether a normal-mapped sprite is there.
constexpr rhi::Format kNormalFormat = rhi::Format::Rgba8Unorm;
// A surface facing the viewer, with no mark: what an empty normal buffer holds.
Vec4 noNormal() noexcept {
    return {0.5F, 0.5F, 1.0F, 0.0F};
}
constexpr u64 kInstanceAlignment = 4;
constexpr u32 kVerticesPerLight = 6; // light2d.vert's two triangles
constexpr u32 kVerticesPerGrid = 6;  // light_apply_pixel.vert's two triangles

// light2d_pixel.frag's push constants.
struct LightSteps {
    f32 cellsPerUnit = 0.0F;
    f32 bands = 0.0F;
    f32 dither = 0.0F;
};

constexpr std::array<rhi::VertexAttribute, 3> kLightAttributes{{
    {.location = 0, .format = rhi::VertexFormat::Float4, .offset = 0},
    {.location = 1, .format = rhi::VertexFormat::Float4, .offset = 16},
    {.location = 3, .format = rhi::VertexFormat::Float4, .offset = 32},
}};
constexpr rhi::VertexBufferLayout kLightBuffer{.stride = sizeof(LightDrawItem),
                                               .stepRate = rhi::VertexStepRate::PerInstance};
// light2d_area.vert: a world position per vertex in buffer 0, the light per instance in buffer 1.
constexpr std::array<rhi::VertexAttribute, 4> kAreaAttributes{{
    {.location = 0, .bufferIndex = 1, .format = rhi::VertexFormat::Float4, .offset = 0},
    {.location = 1, .bufferIndex = 1, .format = rhi::VertexFormat::Float4, .offset = 16},
    {.location = 2, .bufferIndex = 0, .format = rhi::VertexFormat::Float2, .offset = 0},
    {.location = 3, .bufferIndex = 1, .format = rhi::VertexFormat::Float4, .offset = 32},
}};
constexpr std::array<rhi::VertexBufferLayout, 2> kAreaBuffers{{
    {.stride = sizeof(Vec2), .stepRate = rhi::VertexStepRate::PerVertex},
    {.stride = sizeof(LightDrawItem), .stepRate = rhi::VertexStepRate::PerInstance},
}};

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
    // The lights read the normal buffer at set 2.
    const std::array lightGroups{frameLayout, rhi::BindGroupLayoutHandle{}, textureLayout};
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
                                               lighting->m_lightLayout, false, "light2d"));
    TESERRA_TRY_ASSIGN(lighting->m_areaVertex, device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                                          .blob = shaders::kLight2dAreaVert,
                                                                          .debugName = "light area vertex"}));
    TESERRA_TRY_ASSIGN(lighting->m_areaPipeline,
                       lighting->lightPipeline(lighting->m_areaVertex, lighting->m_lightFragment,
                                               lighting->m_lightLayout, true, "light2d area"));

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
                                               lighting->m_pixelLightLayout, false, "light2d pixel"));
    TESERRA_TRY_ASSIGN(lighting->m_flatNormals,
                       device.createTexture({.format = kNormalFormat,
                                             .width = 1,
                                             .height = 1,
                                             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::CopyDst,
                                             .debugName = "Flat normals"}));
    constexpr std::array<u8, 4> kFlatTexel{128, 128, 255, 0};
    device.writeTexture(lighting->m_flatNormals, {.width = 1, .height = 1},
                        std::as_bytes(std::span(kFlatTexel)));
    const std::array flatEntries{rhi::BindGroupEntry{
        .binding = 0, .texture = lighting->m_flatNormals, .sampler = lighting->m_pixelSampler}};
    TESERRA_TRY_ASSIGN(lighting->m_flatNormalsGroup,
                       device.createBindGroup(
                           {.layout = textureLayout, .entries = flatEntries, .debugName = "Flat normals"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelAreaVertex,
                       device.createShaderModule({.stage = rhi::ShaderStage::Vertex,
                                                  .blob = shaders::kLight2dPixelAreaVert,
                                                  .debugName = "pixel light area vertex"}));
    TESERRA_TRY_ASSIGN(lighting->m_pixelAreaPipeline,
                       lighting->lightPipeline(lighting->m_pixelAreaVertex, lighting->m_pixelLightFragment,
                                               lighting->m_pixelLightLayout, true, "light2d pixel area"));
    return lighting;
}

Result<rhi::GraphicsPipelineHandle> Lighting2D::lightPipeline(rhi::ShaderModuleHandle vertex,
                                                              rhi::ShaderModuleHandle fragment,
                                                              rhi::PipelineLayoutHandle layout, bool area,
                                                              const char* name) {
    return m_device.createGraphicsPipeline(
        {.vertexShader = vertex,
         .fragmentShader = fragment,
         .layout = layout,
         .vertexBuffers = area ? std::span<const rhi::VertexBufferLayout>(kAreaBuffers)
                               : std::span<const rhi::VertexBufferLayout>(&kLightBuffer, 1),
         .vertexAttributes = area ? std::span<const rhi::VertexAttribute>(kAreaAttributes)
                                  : std::span<const rhi::VertexAttribute>(kLightAttributes),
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
    m_device.destroy(m_flatNormalsGroup);
    m_device.destroy(m_flatNormals);
    m_device.destroy(m_pixelAreaPipeline);
    m_device.destroy(m_pixelAreaVertex);
    m_device.destroy(m_pixelLightPipeline);
    m_device.destroy(m_pixelSampler);
    m_device.destroy(m_pixelApplyLayout);
    m_device.destroy(m_pixelLightLayout);
    m_device.destroy(m_pixelApplyVertex);
    m_device.destroy(m_pixelLightFragment);
    m_device.destroy(m_pixelLightVertex);
    m_device.destroy(m_areaPipeline);
    m_device.destroy(m_areaVertex);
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
    m_device.destroy(each.normalsGroup);
    m_device.destroy(each.normals);
    m_device.destroy(each.group);
    m_device.destroy(each.texture);
    each = {};
}

bool Lighting2D::makeNormals(Buffer& each) {
    if (!each.normalsGroup.isNull()) {
        return true;
    }
    if (each.texture.isNull()) {
        return false;
    }
    Result<rhi::TextureHandle> texture =
        m_device.createTexture({.format = kNormalFormat,
                                .width = each.size.x,
                                .height = each.size.y,
                                .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled,
                                .debugName = "Normal buffer"});
    if (!texture) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create a {}x{} normal buffer: {}", each.size.x,
                          each.size.y, texture.error());
        return false;
    }
    // Read texel by texel, so the sampler does not matter.
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = *texture, .sampler = m_pixelSampler}};
    Result<rhi::BindGroupHandle> group = m_device.createBindGroup(
        {.layout = m_textureLayout, .entries = entries, .debugName = "Normal buffer"});
    if (!group) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the normal buffer's group: {}",
                          group.error());
        m_device.destroy(*texture);
        return false;
    }
    each.normals = *texture;
    each.normalsGroup = *group;
    return true;
}

CameraData Lighting2D::gridCamera(const LightGrid& grid, f32 time) {
    const Vec2 max = grid.max();
    CameraData camera;
    camera.projection = math::orthographic(grid.min.x, max.x, grid.min.y, max.y, -1.0F, 1.0F);
    camera.viewProjection = camera.projection;
    camera.inverseViewProjection = math::inverse(camera.projection);
    camera.viewportSize = Vec2{grid.size};
    camera.time = time;
    return camera;
}

rhi::BindGroupHandle Lighting2D::takeNormals(Buffer& each) {
    const bool drawn = each.normalsDrawn;
    each.normalsDrawn = false;
    return drawn ? each.normalsGroup : m_flatNormalsGroup;
}

bool Lighting2D::beginNormals(PassContext& context, rhi::CommandList& commands, usize view, UVec2 size,
                              const std::optional<LightGrid>& grid) {
    const UVec2 extent = grid ? grid->size : size;
    Buffer& target = buffer(view, extent, grid.has_value());
    if (!makeNormals(target)) {
        return false;
    }
    commands.beginRenderPass({.colorAttachments = {{.texture = target.normals,
                                                    .loadOp = rhi::LoadOp::Clear,
                                                    .storeOp = rhi::StoreOp::Store,
                                                    .clearColor = noNormal()}}});
    commands.setViewport(
        {.x = 0.0F, .y = 0.0F, .width = static_cast<f32>(extent.x), .height = static_cast<f32>(extent.y)});
    commands.setScissor({.x = 0, .y = 0, .width = extent.x, .height = extent.y});
    if (grid) {
        context.bindCamera(commands, gridCamera(*grid, context.views()[view].camera.time));
    } else {
        context.bindView(commands, view);
    }
    target.normalsDrawn = true;
    return true;
}

void Lighting2D::endNormals(rhi::CommandList& commands) {
    commands.endRenderPass();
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

void Lighting2D::prepare(UploadRing& uploads, std::span<const LightDrawItem> lights,
                         std::span<const LightAreaDrawItem> areas, std::span<const Vec2> areaVertices) {
    m_instances.reset();
    m_lightCount = 0;
    m_areaVertices.reset();
    m_areaDraws.clear();
    if (areaVertices.empty()) {
        areas = {}; // nothing of them to draw
    }
    if (lights.empty() && areas.empty()) {
        return;
    }
    // The instances: the whole squares first, then the light of each area, which its draw starts at.
    const std::optional<UploadRing::Allocation> memory =
        uploads.allocate((lights.size() + areas.size()) * sizeof(LightDrawItem), kInstanceAlignment);
    if (!memory) {
        return; // allocate() asserted
    }
    std::memcpy(memory->memory.data(), lights.data(), lights.size_bytes());
    for (usize each = 0; each < areas.size(); ++each) {
        std::memcpy(memory->memory.subspan((lights.size() + each) * sizeof(LightDrawItem)).data(),
                    &areas[each].light, sizeof(LightDrawItem));
    }
    m_instances = memory;
    m_lightCount = static_cast<u32>(lights.size());
    if (areas.empty()) {
        return;
    }
    const std::optional<UploadRing::Allocation> vertices =
        uploads.allocate(areaVertices.size_bytes(), kInstanceAlignment);
    if (!vertices) {
        return; // allocate() asserted; the squares still draw
    }
    std::memcpy(vertices->memory.data(), areaVertices.data(), areaVertices.size_bytes());
    m_areaVertices = vertices;
    const auto vertexCount = static_cast<u32>(areaVertices.size());
    for (const LightAreaDrawItem& area : areas) {
        // An area that runs past the vertices draws what of it is there.
        const u32 first = std::min(area.firstVertex, vertexCount);
        m_areaDraws.push_back(
            {.firstVertex = first, .vertexCount = std::min(area.vertexCount, vertexCount - first)});
    }
}

template <typename Bind>
void Lighting2D::drawLights(rhi::CommandList& commands, rhi::GraphicsPipelineHandle square,
                            rhi::GraphicsPipelineHandle area, const Bind& bind) {
    if (!m_instances) {
        return;
    }
    if (m_lightCount > 0) {
        commands.bindPipeline(square);
        bind();
        commands.bindVertexBuffer(0, m_instances->buffer, m_instances->offset);
        commands.draw({.vertexCount = kVerticesPerLight, .instanceCount = m_lightCount});
    }
    if (m_areaVertices && !m_areaDraws.empty()) {
        commands.bindPipeline(area);
        bind();
        commands.bindVertexBuffer(0, m_areaVertices->buffer, m_areaVertices->offset);
        commands.bindVertexBuffer(1, m_instances->buffer, m_instances->offset);
        for (usize each = 0; each < m_areaDraws.size(); ++each) {
            const AreaDraw& draw = m_areaDraws[each];
            if (draw.vertexCount > 0) {
                commands.draw({.vertexCount = draw.vertexCount,
                               .firstVertex = draw.firstVertex,
                               .firstInstance = m_lightCount + static_cast<u32>(each)});
            }
        }
    }
}

void Lighting2D::renderBuffer(PassContext& context, rhi::CommandList& commands, usize view, UVec2 size,
                              const Color& ambient) {
    Buffer& target = buffer(view, size, false);
    if (target.texture.isNull()) {
        return;
    }
    target.grid.reset();
    const rhi::BindGroupHandle normals = takeNormals(target);
    commands.beginRenderPass({.colorAttachments = {{.texture = target.texture,
                                                    .loadOp = rhi::LoadOp::Clear,
                                                    .storeOp = rhi::StoreOp::Store,
                                                    .clearColor = {ambient.r, ambient.g, ambient.b, 1.0F}}}});
    if (m_instances) {
        commands.setViewport(
            {.x = 0.0F, .y = 0.0F, .width = static_cast<f32>(size.x), .height = static_cast<f32>(size.y)});
        commands.setScissor({.x = 0, .y = 0, .width = size.x, .height = size.y});
        drawLights(commands, m_lightPipeline, m_areaPipeline, [&] {
            context.bindView(commands, view);
            commands.bindGroup(rhi::kMaterialGroup, normals);
        });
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
    const rhi::BindGroupHandle normals = takeNormals(target);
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
        // A camera of its own: straight down on exactly what the grid covers, one texel a cell.
        const CameraData camera = gridCamera(grid, context.views()[view].camera.time);
        const LightSteps steps{.cellsPerUnit = 1.0F / grid.cell,
                               .bands = static_cast<f32>(bands),
                               .dither = dither ? 1.0F : 0.0F};
        drawLights(commands, m_pixelLightPipeline, m_pixelAreaPipeline, [&] {
            context.bindCamera(commands, camera);
            commands.bindGroup(rhi::kMaterialGroup, normals);
            commands.pushConstants(steps);
        });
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
