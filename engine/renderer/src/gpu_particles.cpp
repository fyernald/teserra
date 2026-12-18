#include <teserra/renderer/gpu_particles.hpp>

#include <teserra/rhi/buffer.hpp>

#include "gpu_particle_renderer.hpp"

#include <algorithm>
#include <format>
#include <numeric>
#include <span>
#include <string>
#include <vector>

namespace teserra::renderer {

namespace {

// Bytes of one particle in each of the two particle buffers: one vec4.
constexpr u64 kParticleStride = 16;

} // namespace

u32 GpuParticlePool::maxCapacity(const rhi::DeviceLimits& limits) noexcept {
    // The alive lists hold two u32s a particle, less than a particle buffer's 16 bytes; every dispatch over
    // the pool stays within the workgroups a dimension may have.
    const u64 byBinding = limits.maxStorageBufferRange / kParticleStride;
    const u64 byDispatch = u64{limits.maxComputeWorkgroupsPerDimension} * kGpuParticleWorkgroupSize;
    return static_cast<u32>(std::min(byBinding, byDispatch));
}

Result<std::unique_ptr<GpuParticlePool>> GpuParticlePool::create(rhi::Device& device, u32 capacity,
                                                                 std::string_view debugName) {
    const u32 most = maxCapacity(device.limits());
    if (capacity == 0 || capacity > most) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "GPU particle pool '{}' asks for {} particles; it can hold 1 to {} on this device",
                    debugName, capacity, most);
    }
    // The constructor is private, so make_unique cannot reach it.
    std::unique_ptr<GpuParticlePool> pool(
        new GpuParticlePool(device, capacity)); // NOLINT(cppcoreguidelines-owning-memory)

    const auto storage = [&](u64 bytes, rhi::BufferUsage extra, std::string_view part) {
        const std::string name = std::format("{} {}", debugName, part);
        return device.createBuffer({.sizeInBytes = bytes,
                                    .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::CopyDst | extra,
                                    .debugName = name});
    };
    TESERRA_TRY_ASSIGN(pool->m_motion, storage(capacity * kParticleStride, rhi::BufferUsage::None, "motion"));
    TESERRA_TRY_ASSIGN(pool->m_life, storage(capacity * kParticleStride, rhi::BufferUsage::None, "life"));
    TESERRA_TRY_ASSIGN(pool->m_free,
                       storage(u64{capacity} * sizeof(u32), rhi::BufferUsage::None, "free list"));
    TESERRA_TRY_ASSIGN(pool->m_alive,
                       storage(u64{capacity} * 2 * sizeof(u32), rhi::BufferUsage::None, "alive lists"));
    TESERRA_TRY_ASSIGN(pool->m_state, storage(sizeof(GpuParticleState), rhi::BufferUsage::Indirect, "state"));
    TESERRA_TRY_ASSIGN(pool->m_curves, storage(sizeof(GpuParticleCurves), rhi::BufferUsage::None, "curves"));

    // Every slot is free: the stack pops slot 0 first. Nothing is alive, so nothing is drawn.
    std::vector<u32> free(capacity);
    std::iota(free.rbegin(), free.rend(), 0U);
    device.writeBuffer(pool->m_free, 0, std::as_bytes(std::span(free)));
    const GpuParticleState state{.freeCount = static_cast<i32>(capacity), .draw = {.vertexCount = 0}};
    device.writeBuffer(pool->m_state, 0, std::as_bytes(std::span(&state, 1)));
    pool->setCurves(GpuParticleCurves{});
    return pool;
}

GpuParticlePool::~GpuParticlePool() {
    m_device.destroy(m_computeGroup);
    m_device.destroy(m_drawGroup);
    m_device.destroy(m_curves);
    m_device.destroy(m_state);
    m_device.destroy(m_alive);
    m_device.destroy(m_free);
    m_device.destroy(m_life);
    m_device.destroy(m_motion);
}

void GpuParticlePool::setCurves(const GpuParticleCurves& curves) {
    m_device.writeBuffer(m_curves, 0, std::as_bytes(std::span(curves)));
}

} // namespace teserra::renderer
