#pragma once

// GPU particles (ADR-0043, docs/architecture/renderer.md#gpu-particles): a GpuParticlePool holds an emitter's
// particles in GPU-only storage buffers. Each frame a GpuParticleDrawItem of the frame packet names the pool
// and what it emits; the sprite pass spawns, ages and moves the pool's particles in a compute pass and draws
// the live ones with one indirect draw. The CPU never learns how many particles live, so a frame costs the
// CPU the same for ten particles or a million.
//
//   std::unique_ptr<GpuParticlePool> pool = *GpuParticlePool::create(device, 100'000, "Sparks");
//   pool->setCurves(bakeGpuParticleCurves([](f32 life) {
//       return GpuParticleCurveSample{.color = {1.0F, 0.6F, 0.2F, 1.0F - life}, .size = 0.1F};
//   }));
//   ...
//   packet.gpuParticles.push_back({.pool = pool.get(),
//                                  .emission = {.spawnCount = 2'000, .deltaTime = dt, .seed = frame},
//                                  .texture = glow});

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/rhi/limits.hpp>

#include <array>
#include <concepts>
#include <memory>
#include <string_view>
#include <type_traits>
#include <unordered_map>

namespace teserra::renderer {

/// Samples of a GPU particle's curves over its life (GpuParticleCurves).
inline constexpr u32 kGpuParticleCurveSamples = 64;

/// What a GPU particle is at one point of its life. Laid out as the shaders read it: two vec4s.
struct GpuParticleCurveSample {
    /// Multiplies the texture, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The particle's width and height in world units, before the transform of its draw item.
    f32 size = 1.0F;
    /// How fast the particle moves along its velocity: 1 as it is, 0 stopped.
    f32 speed = 1.0F;
    /// Unused: fills the second vec4.
    f32 reserved0 = 0.0F;
    /// Unused: fills the second vec4.
    f32 reserved1 = 0.0F;
};
static_assert(sizeof(GpuParticleCurveSample) == 32, "Two vec4s, as the shaders read them");

/// A particle's color, size and speed over its life: sample i is at life i / (kGpuParticleCurveSamples - 1),
/// 0 at birth and 1 at death. The shaders interpolate linearly between samples.
using GpuParticleCurves = std::array<GpuParticleCurveSample, kGpuParticleCurveSamples>;

/// The curves that `sample(life)` gives at each sample's life.
template <class Sample>
    requires std::invocable<Sample&, f32> &&
             std::convertible_to<std::invoke_result_t<Sample&, f32>, GpuParticleCurveSample>
[[nodiscard]] GpuParticleCurves bakeGpuParticleCurves(Sample&& sample) {
    GpuParticleCurves curves{};
    for (u32 i = 0; i < kGpuParticleCurveSamples; ++i) {
        curves[i] = sample(static_cast<f32>(i) / static_cast<f32>(kGpuParticleCurveSamples - 1));
    }
    return curves;
}

/// The storage of one GPU particle emitter: room for `capacity` particles, each 32 bytes in two GPU-only
/// storage buffers, with a free list, two alive lists and the arguments of its indirect draw beside them. It
/// starts empty, with curves of a white particle of size 1 at full speed. Destroy it after the last frame
/// that draws it was submitted, as any GPU resource.
class GpuParticlePool {
public:
    /// Fails with InvalidArgument if `capacity` is 0 or above maxCapacity(), or with the device's error.
    [[nodiscard]] static Result<std::unique_ptr<GpuParticlePool>>
    create(rhi::Device& device, u32 capacity, std::string_view debugName = "GPU particles");
    ~GpuParticlePool();

    GpuParticlePool(const GpuParticlePool&) = delete;
    GpuParticlePool& operator=(const GpuParticlePool&) = delete;
    GpuParticlePool(GpuParticlePool&&) = delete;
    GpuParticlePool& operator=(GpuParticlePool&&) = delete;

    /// The most particles a pool can hold on a device with `limits`: as many as one storage binding of 16
    /// bytes each can see (1 048 576 at the guaranteed 16 MiB).
    [[nodiscard]] static u32 maxCapacity(const rhi::DeviceLimits& limits) noexcept;

    /// The most particles alive at once; spawns past it are dropped.
    [[nodiscard]] u32 capacity() const noexcept { return m_capacity; }
    /// Replaces the curves that every particle of the pool follows, from the next draw on. `tag` names what
    /// they were made from, so a caller can tell when to make them again (curvesTag()).
    void setCurves(const GpuParticleCurves& curves, u64 tag = 0);
    /// The tag of the last setCurves(); 0 for a new pool.
    [[nodiscard]] u64 curvesTag() const noexcept { return m_curvesTag; }

private:
    friend class GpuParticleRenderer;

    GpuParticlePool(rhi::Device& device, u32 capacity) noexcept
        : m_device(device), m_capacity(capacity) {}

    rhi::Device& m_device;
    u32 m_capacity = 0;
    // Position and velocity, then age, lifetime, angle and spin: one vec4 each per particle.
    rhi::BufferHandle m_motion;
    rhi::BufferHandle m_life;
    // The indices of free slots (a stack) and two lists of live ones, read and written in turn.
    rhi::BufferHandle m_free;
    rhi::BufferHandle m_alive;
    // The free count, the two alive counts and the DrawArgs of the live particles (kStateDrawOffset).
    rhi::BufferHandle m_state;
    rhi::BufferHandle m_curves;
    u64 m_curvesTag = 0;

    // What GpuParticleRenderer keeps here: the pool's bind groups, the buffer they read the emission from,
    // the alive list the next step reads, and the step that last ran (and its emission's offset).
    rhi::BindGroupHandle m_computeGroup;
    rhi::BindGroupHandle m_drawGroup;
    rhi::BufferHandle m_groupUniforms;
    u32 m_current = 0;
    u64 m_steppedFrame = 0;
    u32 m_emissionOffset = 0;
};

/// Names the pool of one emitter: the emitter `owner` (an entity's bits) of `scope` (its world).
struct GpuParticlePoolKey {
    /// The world the emitter is in.
    const void* scope = nullptr;
    /// The emitter's entity, as its bits.
    u64 owner = 0;

    /// Keys are equal when they name the same emitter of the same world.
    friend bool operator==(const GpuParticlePoolKey&, const GpuParticlePoolKey&) = default;
};

/// Owns the GPU particle pools of a game's emitters, made when an emitter first asks for one. A pool no
/// acquire() used for `evictAfterFrames` frames is destroyed (its emitter went away or left the GPU), so its
/// particles are gone. A steady-state frame, which makes no pool, allocates nothing.
class GpuParticlePoolCache {
public:
    /// A cache that makes its pools on `device` and destroys a pool unused for `evictAfterFrames` frames.
    explicit GpuParticlePoolCache(rhi::Device& device, u32 evictAfterFrames = 300);
    ~GpuParticlePoolCache();

    GpuParticlePoolCache(const GpuParticlePoolCache&) = delete;
    GpuParticlePoolCache& operator=(const GpuParticlePoolCache&) = delete;
    GpuParticlePoolCache(GpuParticlePoolCache&&) = delete;
    GpuParticlePoolCache& operator=(GpuParticlePoolCache&&) = delete;

    /// Starts a frame: pools unused for evictAfterFrames frames are destroyed.
    void beginFrame();

    /// The pool of `key`, marked as used this frame, with room for `capacity` particles (at most
    /// GpuParticlePool::maxCapacity()): made on first use, and made again, empty, when the capacity changes.
    /// nullptr if it cannot be made, which is logged once until the capacity changes.
    [[nodiscard]] GpuParticlePool* acquire(const GpuParticlePoolKey& key, u32 capacity);

    /// Pools alive.
    [[nodiscard]] usize size() const noexcept { return m_pools.size(); }

private:
    struct KeyHash {
        [[nodiscard]] usize operator()(const GpuParticlePoolKey& key) const noexcept;
    };
    struct Entry {
        // Null when it could not be made for `capacity`.
        std::unique_ptr<GpuParticlePool> pool;
        u32 capacity = 0;
        u64 lastUsedFrame = 0;
    };

    rhi::Device& m_device;
    u32 m_evictAfterFrames;
    u64 m_frame = 0;
    std::unordered_map<GpuParticlePoolKey, Entry, KeyHash> m_pools;
};

} // namespace teserra::renderer
