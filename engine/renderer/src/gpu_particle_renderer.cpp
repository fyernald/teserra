#include "gpu_particle_renderer.hpp"

#include <teserra/core/log.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/renderer/upload_ring.hpp>
#include <teserra/rhi/binding.hpp>
#include <teserra/rhi/pipeline.hpp>
#include <teserra/rhi/shader.hpp>

#include "sprite_blend.hpp"
#include <teserra_renderer/shaders.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>

namespace teserra::renderer {

namespace {

// The bindings of a pool's compute group (set 0 of the compute shaders); the Emission block is binding 0.
constexpr u32 kComputeMotion = 1;
constexpr u32 kComputeLife = 2;
constexpr u32 kComputeFree = 3;
constexpr u32 kComputeAlive = 4;
constexpr u32 kComputeState = 5;
constexpr u32 kComputeCurves = 6;
// The bindings of a pool's draw group (set 1 of particles.vert); the Emission block is binding 0.
constexpr u32 kDrawMotion = 1;
constexpr u32 kDrawLife = 2;
constexpr u32 kDrawAlive = 3;
constexpr u32 kDrawCurves = 4;
// The set of the draw group.
constexpr u32 kParticleGroup = rhi::kPassGroup;

constexpr u32 workgroupsFor(u32 invocations) noexcept {
    return (invocations + kGpuParticleWorkgroupSize - 1) / kGpuParticleWorkgroupSize;
}

GpuParticleUniforms uniformsOf(const GpuParticleDrawItem& item, u32 capacity, u32 current) noexcept {
    const GpuParticleEmission& emission = item.emission;
    return {
        .world = item.world,
        .originTurn = {emission.origin.x, emission.origin.y, emission.turn, emission.deltaTime},
        .lifeSpeed = {emission.lifetime, emission.lifetimeJitter, emission.speed, emission.speedJitter},
        .shape = {emission.direction, emission.spread, emission.drag, 0.0F},
        .areaGravity = {emission.spawnArea.x, emission.spawnArea.y, emission.gravity.x, emission.gravity.y},
        .rotation = {emission.startAngle, emission.startAngleJitter, emission.angularVelocity,
                     emission.angularVelocityJitter},
        .counts = {std::min(emission.spawnCount, capacity), capacity, current, emission.seed},
    };
}

} // namespace

Result<std::unique_ptr<GpuParticleRenderer>>
GpuParticleRenderer::create(rhi::Device& device, rhi::BindGroupLayoutHandle frameLayout,
                            rhi::BindGroupLayoutHandle textureLayout) {
    // The constructor is private, so make_unique cannot reach it.
    std::unique_ptr<GpuParticleRenderer> renderer(
        new GpuParticleRenderer(device)); // NOLINT(cppcoreguidelines-owning-memory)

    const auto shader = [&](rhi::ShaderStage stage, std::span<const std::byte> blob, std::string_view name) {
        return device.createShaderModule({.stage = stage, .blob = blob, .debugName = name});
    };
    using rhi::ShaderStage;
    TESERRA_TRY_ASSIGN(renderer->m_emitShader,
                       shader(ShaderStage::Compute, shaders::kParticlesEmitComp, "particles_emit"));
    TESERRA_TRY_ASSIGN(renderer->m_updateShader,
                       shader(ShaderStage::Compute, shaders::kParticlesUpdateComp, "particles_update"));
    TESERRA_TRY_ASSIGN(renderer->m_argumentsShader,
                       shader(ShaderStage::Compute, shaders::kParticlesArgsComp, "particles_args"));
    TESERRA_TRY_ASSIGN(renderer->m_vertexShader,
                       shader(ShaderStage::Vertex, shaders::kParticlesVert, "particles vertex"));
    TESERRA_TRY_ASSIGN(renderer->m_fragmentShader,
                       shader(ShaderStage::Fragment, shaders::kSpriteUnlitFrag, "particles fragment"));
    TESERRA_TRY_ASSIGN(renderer->m_premultipliedShader,
                       shader(ShaderStage::Fragment, shaders::kSpriteUnlitPremultipliedFrag,
                              "particles premultiplied fragment"));

    using rhi::BindingType;
    const auto entry = [](u32 binding, BindingType type, ShaderStage stage) {
        return rhi::BindGroupLayoutEntry{.binding = binding, .type = type, .visibility = stage};
    };
    const std::array computeEntries{
        rhi::BindGroupLayoutEntry{.binding = 0,
                                  .type = BindingType::UniformBuffer,
                                  .visibility = ShaderStage::Compute,
                                  .hasDynamicOffset = true},
        entry(kComputeMotion, BindingType::ReadWriteStorageBuffer, ShaderStage::Compute),
        entry(kComputeLife, BindingType::ReadWriteStorageBuffer, ShaderStage::Compute),
        entry(kComputeFree, BindingType::ReadWriteStorageBuffer, ShaderStage::Compute),
        entry(kComputeAlive, BindingType::ReadWriteStorageBuffer, ShaderStage::Compute),
        entry(kComputeState, BindingType::ReadWriteStorageBuffer, ShaderStage::Compute),
        entry(kComputeCurves, BindingType::StorageBuffer, ShaderStage::Compute),
    };
    TESERRA_TRY_ASSIGN(
        renderer->m_computeLayout,
        device.createBindGroupLayout({.entries = computeEntries, .debugName = "GPU particles"}));
    const std::array drawEntries{
        rhi::BindGroupLayoutEntry{.binding = 0,
                                  .type = BindingType::UniformBuffer,
                                  .visibility = ShaderStage::Vertex,
                                  .hasDynamicOffset = true},
        entry(kDrawMotion, BindingType::StorageBuffer, ShaderStage::Vertex),
        entry(kDrawLife, BindingType::StorageBuffer, ShaderStage::Vertex),
        entry(kDrawAlive, BindingType::StorageBuffer, ShaderStage::Vertex),
        entry(kDrawCurves, BindingType::StorageBuffer, ShaderStage::Vertex),
    };
    TESERRA_TRY_ASSIGN(
        renderer->m_drawLayout,
        device.createBindGroupLayout({.entries = drawEntries, .debugName = "GPU particle draws"}));

    const std::array computeGroups{renderer->m_computeLayout};
    TESERRA_TRY_ASSIGN(renderer->m_computePipelineLayout,
                       device.createPipelineLayout({.groups = computeGroups, .debugName = "GPU particles"}));
    const std::array drawGroups{frameLayout, renderer->m_drawLayout, textureLayout};
    TESERRA_TRY_ASSIGN(
        renderer->m_drawPipelineLayout,
        device.createPipelineLayout({.groups = drawGroups, .debugName = "GPU particle draws"}));

    const auto compute = [&](rhi::ShaderModuleHandle module, std::string_view name) {
        return device.createComputePipeline(
            {.shader = module, .layout = renderer->m_computePipelineLayout, .debugName = name});
    };
    TESERRA_TRY_ASSIGN(renderer->m_emit, compute(renderer->m_emitShader, "particles_emit"));
    TESERRA_TRY_ASSIGN(renderer->m_update, compute(renderer->m_updateShader, "particles_update"));
    TESERRA_TRY_ASSIGN(renderer->m_arguments, compute(renderer->m_argumentsShader, "particles_args"));
    return renderer;
}

GpuParticleRenderer::~GpuParticleRenderer() {
    for (const Pipeline& pipeline : m_pipelines) {
        m_device.destroy(pipeline.pipeline);
    }
    m_device.destroy(m_arguments);
    m_device.destroy(m_update);
    m_device.destroy(m_emit);
    m_device.destroy(m_drawPipelineLayout);
    m_device.destroy(m_computePipelineLayout);
    m_device.destroy(m_drawLayout);
    m_device.destroy(m_computeLayout);
    m_device.destroy(m_premultipliedShader);
    m_device.destroy(m_fragmentShader);
    m_device.destroy(m_vertexShader);
    m_device.destroy(m_argumentsShader);
    m_device.destroy(m_updateShader);
    m_device.destroy(m_emitShader);
}

bool GpuParticleRenderer::prepareGroups(GpuParticlePool& pool, rhi::BufferHandle uniforms) {
    if (!pool.m_computeGroup.isNull() && !pool.m_drawGroup.isNull() && pool.m_groupUniforms == uniforms) {
        return true;
    }
    m_device.destroy(pool.m_computeGroup);
    m_device.destroy(pool.m_drawGroup);
    pool.m_computeGroup = {};
    pool.m_drawGroup = {};
    // The Emission block moves through the upload ring by its dynamic offset.
    const rhi::BufferBinding emission{.buffer = uniforms, .size = sizeof(GpuParticleUniforms)};
    const auto bound = [](u32 binding, rhi::BufferHandle buffer) {
        return rhi::BindGroupEntry{.binding = binding, .buffer = {.buffer = buffer}};
    };
    const std::array computeEntries{
        rhi::BindGroupEntry{.binding = 0, .buffer = emission},
        bound(kComputeMotion, pool.m_motion),
        bound(kComputeLife, pool.m_life),
        bound(kComputeFree, pool.m_free),
        bound(kComputeAlive, pool.m_alive),
        bound(kComputeState, pool.m_state),
        bound(kComputeCurves, pool.m_curves),
    };
    const std::array drawEntries{
        rhi::BindGroupEntry{.binding = 0, .buffer = emission},
        bound(kDrawMotion, pool.m_motion),
        bound(kDrawLife, pool.m_life),
        bound(kDrawAlive, pool.m_alive),
        bound(kDrawCurves, pool.m_curves),
    };
    Result<rhi::BindGroupHandle> computeGroup = m_device.createBindGroup(
        {.layout = m_computeLayout, .entries = computeEntries, .debugName = "GPU particles"});
    Result<rhi::BindGroupHandle> drawGroup = m_device.createBindGroup(
        {.layout = m_drawLayout, .entries = drawEntries, .debugName = "GPU particle draws"});
    if (!computeGroup || !drawGroup) {
        TESERRA_LOG_ERROR(LogCategory::Renderer,
                          "Could not create the bind groups of a GPU particle pool: {}",
                          computeGroup ? drawGroup.error() : computeGroup.error());
        m_device.destroy(computeGroup.value_or(rhi::BindGroupHandle{}));
        m_device.destroy(drawGroup.value_or(rhi::BindGroupHandle{}));
        return false;
    }
    pool.m_computeGroup = *computeGroup;
    pool.m_drawGroup = *drawGroup;
    pool.m_groupUniforms = uniforms;
    return true;
}

u32 GpuParticleRenderer::step(PassContext& context, rhi::CommandList& commands,
                              std::span<const GpuParticleDrawItem> items) {
    ++m_frame;
    u32 stepped = 0;
    for (const GpuParticleDrawItem& item : items) {
        GpuParticlePool* const pool = item.pool;
        if (pool == nullptr || pool->m_steppedFrame == m_frame) {
            continue; // no pool, or stepped by an earlier item
        }
        const std::optional<UploadRing::Allocation> uploaded = context.uploads().allocate(
            sizeof(GpuParticleUniforms), context.device().limits().uniformBufferOffsetAlignment);
        if (!uploaded || !prepareGroups(*pool, uploaded->buffer)) {
            continue; // allocate() asserted, or the failure was logged
        }
        // A second item with the same pool draws the particles again: it spawns nothing.
        const GpuParticleUniforms uniforms = uniformsOf(item, pool->m_capacity, pool->m_current);
        std::memcpy(uploaded->memory.data(), &uniforms, sizeof(uniforms));
        const std::array offset{static_cast<u32>(uploaded->offset)}; // the ring is smaller than 4 GiB

        if (stepped == 0) {
            commands.pushDebugGroup("GPU particles");
            commands.beginComputePass();
        }
        const auto run = [&](rhi::ComputePipelineHandle pipeline, u32 workgroups) {
            commands.bindPipeline(pipeline);
            commands.bindGroup(0, pool->m_computeGroup, offset);
            commands.dispatch({.x = workgroups});
        };
        if (uniforms.counts[0] > 0) {
            run(m_emit, workgroupsFor(uniforms.counts[0]));
        }
        // Over every slot: the GPU alone knows how many are alive, and the shader stops past them.
        run(m_update, workgroupsFor(pool->m_capacity));
        run(m_arguments, 1);

        pool->m_steppedFrame = m_frame;
        pool->m_emissionOffset = offset[0];
        pool->m_current = 1 - pool->m_current;
        ++stepped;
    }
    if (stepped > 0) {
        commands.endComputePass();
        commands.popDebugGroup();
    }
    return stepped;
}

rhi::GraphicsPipelineHandle GpuParticleRenderer::pipeline(const FrameTarget& target, SpriteBlend blend) {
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
        .layout = m_drawPipelineLayout,
        // No vertex buffers: the vertex shader reads the particles from storage buffers.
        .colorBlend = {blendState(blend)},
        .targets = target.layout(),
        .debugName = "particles",
    });
    if (!created) {
        TESERRA_LOG_ERROR(LogCategory::Renderer, "Could not create the {} GPU particle pipeline: {}",
                          blendName(blend), created.error());
    }
    const rhi::GraphicsPipelineHandle handle = created.value_or(rhi::GraphicsPipelineHandle{});
    m_pipelines.push_back(
        {.format = target.format, .depthFormat = target.depthFormat, .blend = blend, .pipeline = handle});
    return handle;
}

bool GpuParticleRenderer::draw(rhi::CommandList& commands, const FrameTarget& target,
                               const GpuParticleDrawItem& item, rhi::BindGroupHandle textureGroup) {
    const GpuParticlePool* const pool = item.pool;
    if (pool == nullptr || pool->m_steppedFrame != m_frame || textureGroup.isNull()) {
        return false;
    }
    const rhi::GraphicsPipelineHandle drawPipeline = pipeline(target, item.blend);
    if (drawPipeline.isNull()) {
        return false; // logged when creation failed
    }
    commands.bindPipeline(drawPipeline);
    const std::array offset{pool->m_emissionOffset};
    commands.bindGroup(kParticleGroup, pool->m_drawGroup, offset);
    commands.bindGroup(rhi::kMaterialGroup, textureGroup);
    commands.drawIndirect({.buffer = pool->m_state, .offset = kGpuParticleStateDrawOffset});
    return true;
}

} // namespace teserra::renderer
