#pragma once

// Steps and draws GPU particle pools for the sprite pass (ADR-0043,
// docs/architecture/renderer.md#gpu-particles). Each frame, before the sprite pass begins its render passes,
// step() records one compute pass: for each pool of the packet, an emit dispatch pops free slots for the
// frame's spawns, an update dispatch ages and moves the live particles from one alive list into the other
// (the dead go back on the free list), and an arguments dispatch writes the DrawArgs of the new alive list.
// draw() then draws a pool's live particles with one indirect draw of six vertices a particle, which the
// vertex shader places from the storage buffers.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/render_pass.hpp>
#include <teserra/rhi/command_args.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace teserra::renderer {

class GpuParticlePool;

/// Invocations of a workgroup of the particle compute shaders (`local_size_x`).
inline constexpr u32 kGpuParticleWorkgroupSize = 256;

/// A pool's state buffer, as the shaders read and write it (std430): the count of free slots (an int, so a
/// pop past the bottom can be seen and undone), the count of each alive list, and the DrawArgs of the
/// particles to draw.
struct GpuParticleState {
    i32 freeCount = 0;
    std::array<u32, 2> aliveCount{};
    u32 reserved = 0;
    rhi::DrawArgs draw{};
};
static_assert(sizeof(GpuParticleState) == 32, "The std430 layout of the shaders' State block");

/// Where in the state buffer the DrawArgs start.
inline constexpr u64 kGpuParticleStateDrawOffset = 16;

/// The emission block of the particle shaders (std140), filled from a GpuParticleDrawItem each frame.
struct GpuParticleUniforms {
    Mat4 world{1.0F};
    /// x, y: the origin; z: the turn; w: the frame's delta time.
    Vec4 originTurn{0.0F};
    /// The lifetime, its jitter, the speed and its jitter.
    Vec4 lifeSpeed{0.0F};
    /// The direction, the spread and the drag; w is unused.
    Vec4 shape{0.0F};
    /// x, y: the spawn area; z, w: the gravity.
    Vec4 areaGravity{0.0F};
    /// The start angle, its jitter, the angular velocity and its jitter.
    Vec4 rotation{0.0F};
    /// The spawn count, the capacity, the alive list the step reads (the other is drawn) and the seed.
    std::array<u32, 4> counts{};
};
static_assert(sizeof(GpuParticleUniforms) == 160, "The std140 layout of the shaders' Emission block");

/// The particle compute pipelines and draw pipelines, and the layouts of the pools' bind groups.
class GpuParticleRenderer {
public:
    /// `frameLayout` is set 0 of the draw pipelines (the camera), `textureLayout` their set 2 (the texture).
    [[nodiscard]] static Result<std::unique_ptr<GpuParticleRenderer>>
    create(rhi::Device& device, rhi::BindGroupLayoutHandle frameLayout,
           rhi::BindGroupLayoutHandle textureLayout);
    ~GpuParticleRenderer();

    GpuParticleRenderer(const GpuParticleRenderer&) = delete;
    GpuParticleRenderer& operator=(const GpuParticleRenderer&) = delete;
    GpuParticleRenderer(GpuParticleRenderer&&) = delete;
    GpuParticleRenderer& operator=(GpuParticleRenderer&&) = delete;

    /// Records the compute pass that steps the pools of `items`, each once; nothing without a pool. Call it
    /// outside a render pass. Returns the pools stepped.
    u32 step(PassContext& context, rhi::CommandList& commands, std::span<const GpuParticleDrawItem> items);
    /// Draws the live particles of `item`'s pool into `target`, inside its render pass with the view bound;
    /// false if the pool was not stepped this frame or the pipeline or groups could not be made. Binds its
    /// pipeline, set 1 and set 2 (`textureGroup`).
    [[nodiscard]] bool draw(rhi::CommandList& commands, const FrameTarget& target,
                            const GpuParticleDrawItem& item, rhi::BindGroupHandle textureGroup);
    /// The draw pipeline for `blend` into targets like `target`, made on first use; null if that failed.
    [[nodiscard]] rhi::GraphicsPipelineHandle pipeline(const FrameTarget& target, SpriteBlend blend);

private:
    struct Pipeline {
        rhi::Format format = rhi::Format::Undefined;
        rhi::Format depthFormat = rhi::Format::Undefined;
        SpriteBlend blend = SpriteBlend::Alpha;
        rhi::GraphicsPipelineHandle pipeline;
    };

    explicit GpuParticleRenderer(rhi::Device& device) noexcept
        : m_device(device) {}

    // Makes `pool`'s bind groups over `uniforms` (the upload ring) if it has none or they read another
    // buffer.
    [[nodiscard]] bool prepareGroups(GpuParticlePool& pool, rhi::BufferHandle uniforms);

    rhi::Device& m_device;
    rhi::ShaderModuleHandle m_emitShader;
    rhi::ShaderModuleHandle m_updateShader;
    rhi::ShaderModuleHandle m_argumentsShader;
    rhi::ShaderModuleHandle m_vertexShader;
    rhi::ShaderModuleHandle m_fragmentShader;
    rhi::ShaderModuleHandle m_premultipliedShader;
    rhi::BindGroupLayoutHandle m_computeLayout;
    rhi::BindGroupLayoutHandle m_drawLayout;
    rhi::PipelineLayoutHandle m_computePipelineLayout;
    rhi::PipelineLayoutHandle m_drawPipelineLayout;
    rhi::ComputePipelineHandle m_emit;
    rhi::ComputePipelineHandle m_update;
    rhi::ComputePipelineHandle m_arguments;
    std::vector<Pipeline> m_pipelines;
    // Counts the frames step() ran, so each pool is stepped once a frame and drawn only after its step.
    u64 m_frame = 0;
};

} // namespace teserra::renderer
