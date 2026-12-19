// GPU particles on a real OpenGL driver (ADR-0043): one frame steps a pool in the compute pass and draws it
// with an indirect draw, and the output is read back. A particle that spawns and dies in the same step is not
// drawn. Skipped on machines without a window system or an OpenGL 4.5 driver; CI runs them on Mesa's
// llvmpipe, and the null-backend tests cover the same commands.

#include <teserra/engine/app.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/rhi/buffer.hpp>
#include <teserra/rhi/texture.hpp>
#include <teserra/test/gpu.hpp>

#include "gpu_backend.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstring>
#include <format>
#include <memory>
#include <span>

using namespace teserra;
using namespace teserra::engine;

#if TESERRA_HAS_RHI_OPENGL

namespace {

using Rgba = std::array<u8, 4>;
constexpr Rgba kWhite{255, 255, 255, 255};
constexpr Rgba kRed{255, 0, 0, 255};
constexpr UVec2 kOutputSize{8, 8};

// Renders one frame of `particles` over a red clear color through a camera 2 units tall, and returns the
// output's center texel.
Rgba renderCenter(App& app, const renderer::GpuParticleDrawItem& particles) {
    rhi::Device& device = app.device();
    const rhi::TextureHandle output =
        *device.createTexture({.format = rhi::Format::Rgba8Unorm,
                               .width = kOutputSize.x,
                               .height = kOutputSize.y,
                               .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::CopySrc,
                               .debugName = "Output"});
    const rhi::BufferHandle readback =
        *device.createBuffer({.sizeInBytes = u64{kOutputSize.x} * kOutputSize.y * 4,
                              .usage = rhi::BufferUsage::CopyDst,
                              .memory = rhi::MemoryLocation::Readback,
                              .debugName = "Readback"});

    renderer::FramePacket packet;
    renderer::RenderView view = renderer::renderView(
        renderer::Camera{.projection = renderer::Orthographic{.height = 2.0F}}, Mat4{1.0F}, kOutputSize);
    view.clearColor = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    packet.views.push_back(view);
    packet.gpuParticles.push_back(particles);

    const int exitCode = app.run({.render = [&](App& running, rhi::CommandList& commands) {
        running.renderer().render(
            packet, {.texture = output, .format = rhi::Format::Rgba8Unorm, .size = kOutputSize}, commands);
        commands.copyTextureToBuffer(
            {.buffer = readback, .texture = output, .width = kOutputSize.x, .height = kOutputSize.y});
    }});
    REQUIRE(exitCode == 0);
    device.waitIdle();

    Rgba center{};
    const usize texel = (usize{kOutputSize.y / 2} * kOutputSize.x) + (kOutputSize.x / 2);
    std::memcpy(center.data(), device.map(readback).subspan(texel * 4, 4).data(), center.size());
    device.destroy(readback);
    device.destroy(output);
    return center;
}

// A white particle twice the camera's height, still at the origin, that lives 10 seconds.
renderer::GpuParticleDrawItem bigParticle(renderer::GpuParticlePool& pool, rhi::TextureHandle texture,
                                          f32 lifetime, f32 deltaTime) {
    pool.setCurves(
        renderer::bakeGpuParticleCurves([](f32) { return renderer::GpuParticleCurveSample{.size = 4.0F}; }));
    return {.pool = &pool,
            .emission = {.spawnCount = 1, .deltaTime = deltaTime, .lifetime = lifetime, .speed = 0.0F},
            .texture = texture,
            .blend = renderer::SpriteBlend::Alpha};
}

} // namespace

TEST_CASE("GPU particles: a spawned particle is drawn in the frame it spawns on the GPU",
          "[engine][renderer][particles][gpu]") {
    App app{{
        .title = "GPU particles test",
        .windowSize = {64, 64},
        .windowVisible = false,
        .backend = test::gpuTestBackend(),
        .maxFrames = 1,
    }};
    if (!app.isInitialized()) {
        REQUIRE(app.initError()->code == ErrorCode::DeviceFailure);
        TESERRA_SKIP_WITHOUT_GPU(
            "No window system or OpenGL 4.5 driver: " << std::format("{}", *app.initError()));
    }
    rhi::Device& device = app.device();
    const rhi::TextureHandle white =
        *device.createTexture({.format = rhi::Format::Rgba8Unorm, .debugName = "White"});
    device.writeTexture(white, {.width = 1, .height = 1}, std::as_bytes(std::span(kWhite)));
    const std::unique_ptr<renderer::GpuParticlePool> pool = *renderer::GpuParticlePool::create(device, 64);

    CHECK(renderCenter(app, bigParticle(*pool, white, 10.0F, 0.016F)) == kWhite);
    device.destroy(white);
}

TEST_CASE("GPU particles: a particle that dies in its first step is not drawn on the GPU",
          "[engine][renderer][particles][gpu]") {
    App app{{
        .title = "GPU particles test",
        .windowSize = {64, 64},
        .windowVisible = false,
        .backend = test::gpuTestBackend(),
        .maxFrames = 1,
    }};
    if (!app.isInitialized()) {
        REQUIRE(app.initError()->code == ErrorCode::DeviceFailure);
        TESERRA_SKIP_WITHOUT_GPU(
            "No window system or OpenGL 4.5 driver: " << std::format("{}", *app.initError()));
    }
    rhi::Device& device = app.device();
    const rhi::TextureHandle white =
        *device.createTexture({.format = rhi::Format::Rgba8Unorm, .debugName = "White"});
    device.writeTexture(white, {.width = 1, .height = 1}, std::as_bytes(std::span(kWhite)));
    const std::unique_ptr<renderer::GpuParticlePool> pool = *renderer::GpuParticlePool::create(device, 64);

    // It lives 0.01 seconds; the step is a second long.
    CHECK(renderCenter(app, bigParticle(*pool, white, 0.01F, 1.0F)) == kRed);
    device.destroy(white);
}

#endif
