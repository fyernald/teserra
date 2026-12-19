// GPU particle pools (ADR-0043) on the null backend: how many particles a device lets a pool hold, pools that
// ask for none or too many, the buffers a pool makes, curves baked from a function of life, and the cache
// that keeps a pool per emitter.

#include <teserra/renderer/gpu_particles.hpp>

#include <teserra/rhi_null/null_device.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace teserra;
using namespace teserra::renderer;

TEST_CASE("GPU particles: a pool holds as many particles as one storage binding of vec4s can see",
          "[renderer][particles]") {
    CHECK(GpuParticlePool::maxCapacity(rhi::DeviceLimits{}) == 1'048'576); // 16 MiB / 16 bytes
    // Few workgroups a dispatch limit it too.
    CHECK(GpuParticlePool::maxCapacity(
              {.maxStorageBufferRange = 1U << 30U, .maxComputeWorkgroupsPerDimension = 100}) == 25'600);
}

TEST_CASE("GPU particles: a pool of no particles or of too many is refused", "[renderer][particles]") {
    const std::unique_ptr<rhi::null::NullDevice> device =
        rhi::null::createHeadlessDevice({.enableValidation = true});
    const usize objects = device->liveObjectCount();

    const Result<std::unique_ptr<GpuParticlePool>> none = GpuParticlePool::create(*device, 0, "None");
    REQUIRE_FALSE(none.has_value());
    CHECK(none.error().code == ErrorCode::InvalidArgument);
    const u32 tooMany = GpuParticlePool::maxCapacity(device->limits()) + 1;
    const Result<std::unique_ptr<GpuParticlePool>> many = GpuParticlePool::create(*device, tooMany, "Many");
    REQUIRE_FALSE(many.has_value());
    CHECK(many.error().code == ErrorCode::InvalidArgument);
    CHECK(device->liveObjectCount() == objects);
}

TEST_CASE("GPU particles: a pool makes its six buffers and destroys them", "[renderer][particles]") {
    const std::unique_ptr<rhi::null::NullDevice> device =
        rhi::null::createHeadlessDevice({.enableValidation = true});
    const usize objects = device->liveObjectCount();
    {
        Result<std::unique_ptr<GpuParticlePool>> pool = GpuParticlePool::create(*device, 5000, "Sparks");
        REQUIRE(pool.has_value());
        CHECK((*pool)->capacity() == 5000);
        CHECK(device->liveObjectCount() == objects + 6);
        (*pool)->setCurves(GpuParticleCurves{});
    }
    CHECK(device->liveObjectCount() == objects);
}

TEST_CASE("GPU particles: curves are baked from birth to death", "[renderer][particles]") {
    const GpuParticleCurves curves = bakeGpuParticleCurves([](f32 life) {
        return GpuParticleCurveSample{
            .color = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F - life}, .size = 2.0F * life, .speed = 1.0F};
    });
    CHECK(curves.front().size == 0.0F);
    CHECK(curves.front().color.a == 1.0F);
    CHECK(curves.back().size == 2.0F);
    CHECK(curves.back().color.a == 0.0F);
    CHECK(curves[kGpuParticleCurveSamples / 2].size > 0.9F);
}

TEST_CASE("GPU particles: the cache keeps a pool per emitter, remakes it for a new capacity and evicts it",
          "[renderer][particles]") {
    const std::unique_ptr<rhi::null::NullDevice> device =
        rhi::null::createHeadlessDevice({.enableValidation = true});
    const usize objects = device->liveObjectCount();
    {
        GpuParticlePoolCache cache{*device, 2};
        const int world = 0;
        const GpuParticlePoolKey sparks{.scope = &world, .owner = 1};
        cache.beginFrame();
        GpuParticlePool* const first = cache.acquire(sparks, 100);
        REQUIRE(first != nullptr);
        CHECK(cache.acquire(sparks, 100) == first);
        CHECK(cache.acquire({.scope = &world, .owner = 2}, 100) != first);
        CHECK(cache.size() == 2);
        GpuParticlePool* const bigger = cache.acquire(sparks, 200);
        REQUIRE(bigger != nullptr);
        CHECK(bigger->capacity() == 200);
        CHECK(bigger->curvesTag() == 0); // a new pool

        for (int frame = 0; frame < 3; ++frame) { // only sparks is used
            cache.beginFrame();
            static_cast<void>(cache.acquire(sparks, 200));
        }
        CHECK(cache.size() == 1);
    }
    CHECK(device->liveObjectCount() == objects);
}
