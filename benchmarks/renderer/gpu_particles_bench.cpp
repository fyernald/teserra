// GPU particles (ADR-0043): the GPU time of stepping and drawing one pool of 1,000,000 live additive
// particles, a few pixels each, over a 1920 x 1080 frame, from the timer queries of the debug groups ("GPU
// particles" is the compute pass, "Sprites" the pass that draws them). Emission keeps the pool full. Needs a
// GPU. Run the Release build: `teserra_renderer_bench "[gpu_particles]"`. The budget is 1.0 ms for the
// compute pass.

#include <teserra/core/types.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/gpu_timing.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <numbers>
#include <string>

using namespace teserra;

namespace {

constexpr UVec2 kOutputSize{1920U, 1080U};
constexpr f32 kViewHeight = 40.0F;
constexpr u32 kParticles = 1'000'000;
constexpr f32 kLifetime = 2.0F;
constexpr f32 kStep = 1.0F / 60.0F;
// Long enough for the pool to fill: more than a lifetime of frames.
constexpr int kWarmUpFrames = 150;
constexpr int kMeasuredFrames = 200;

struct Times {
    f64 totalMs = 0.0;
    u32 samples = 0;
    [[nodiscard]] f64 average() const { return samples != 0 ? totalMs / samples : 0.0; }
};

} // namespace

TEST_CASE("GPU particles: GPU time of 1,000,000 particles at 1080p",
          "[renderer][gpu_particles][!benchmark]") {
    engine::App app{{.title = "Teserra GPU particles benchmark",
                     .windowSize = {640, 360},
                     .windowVisible = false,
                     .backend = rhi::Backend::OpenGL}};
    if (!app.isInitialized()) {
        SKIP("No window system or GPU driver");
    }
    rhi::Device& device = app.device();
    REQUIRE(device.isGpuTimingSupported());

    const renderer::FrameTarget output{.texture =
                                           *device.createTexture({.format = rhi::Format::Rgba8Srgb,
                                                                  .width = kOutputSize.x,
                                                                  .height = kOutputSize.y,
                                                                  .usage = rhi::TextureUsage::RenderTarget,
                                                                  .debugName = "Bench output"}),
                                       .format = rhi::Format::Rgba8Srgb,
                                       .size = kOutputSize};
    const rhi::TextureHandle white = *device.createTexture({.width = 1, .height = 1});
    constexpr std::array<std::byte, 4> kWhiteTexel{std::byte{255}, std::byte{255}, std::byte{255},
                                                   std::byte{255}};
    device.writeTexture(white, {.width = 1, .height = 1}, kWhiteTexel);

    std::unique_ptr<renderer::GpuParticlePool> pool = *renderer::GpuParticlePool::create(device, kParticles);
    pool->setCurves(renderer::bakeGpuParticleCurves([](f32 life) {
        return renderer::GpuParticleCurveSample{
            .color = {.r = 0.4F, .g = 0.8F, .b = 1.0F, .a = 0.6F - (0.6F * life)},
            .size = 0.12F - (0.08F * life)};
    }));

    renderer::FramePacket packet;
    packet.views.push_back(
        renderer::renderView(renderer::Camera{.projection = renderer::Orthographic{.height = kViewHeight}},
                             Mat4{1.0F}, kOutputSize));
    // A fountain that spawns a lifetime's worth of particles over a lifetime of frames: the pool stays full.
    const auto perFrame = static_cast<u32>(static_cast<f32>(kParticles) * kStep / kLifetime) + 1;
    packet.gpuParticles.push_back({.pool = pool.get(),
                                   .emission = {.spawnCount = perFrame,
                                                .deltaTime = kStep,
                                                .origin = {0.0F, -18.0F},
                                                .lifetime = kLifetime,
                                                .speed = 18.0F,
                                                .speedJitter = 6.0F,
                                                .direction = std::numbers::pi_v<f32> * 0.5F,
                                                .spread = 0.9F,
                                                .gravity = {0.0F, -9.0F}},
                                   .texture = white});

    std::map<std::string, Times, std::less<>> gpu;
    u64 first = 0;
    u64 last = 0;
    device.setGpuTiming(true);
    // The frames after the measured ones bring the last measured timings back.
    for (int frame = 0; frame < kWarmUpFrames + kMeasuredFrames + 8; ++frame) {
        if (frame == kWarmUpFrames) {
            first = device.frameNumber();
            last = first + kMeasuredFrames;
        }
        packet.gpuParticles[0].emission.seed = static_cast<u32>(frame) + 1;
        device.beginFrame();
        rhi::CommandList& commands = device.acquireCommandList();
        app.renderer().render(packet, output, commands);
        device.submit(commands);
        device.endFrame();
        device.forEachGpuTiming([&](const rhi::GpuTiming& timing) {
            if (timing.frame >= first && timing.frame < last) {
                Times& times = gpu[std::string(timing.name)];
                times.totalMs += static_cast<f64>(timing.durationNs()) / 1.0e6;
                ++times.samples;
            }
        });
    }
    device.waitIdle();

    std::string report = std::format("{} particles: GPU", kParticles);
    for (const auto& [name, times] : gpu) {
        report += std::format(" | {} {:.3f} ms ({} frames)", name, times.average(), times.samples);
    }
    WARN(report);
    CHECK(gpu.contains("GPU particles"));

    pool.reset();
    device.destroy(white);
    device.destroy(output.texture);
}
