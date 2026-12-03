// 2D lights (#434): 1,000 and 5,000 lights of radius 1 over a ground of 720 sprites, seen 20 world units tall
// (so a light spans about a tenth of the view's height). Two cases, measured apart:
// - CPU: a scene's Extract of that many flickering lights.
// - GPU and CPU of the frame at 1920 x 1080 with the default half-size light buffer: the GPU time of the
//   sprite pass and, inside it, of the light buffer ("Lights") and its application ("Light apply"), and the
//   CPU time of recording and submitting the frame. Needs a GPU; unlit and ambient-only frames are measured
//   for comparison.
// Run the Release build: `teserra_renderer_bench "[lights]"`.

#include <teserra/core/types.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/gpu_timing.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <map>
#include <random>
#include <string>

using namespace teserra;

namespace {

constexpr UVec2 kOutputSize{1920U, 1080U};
constexpr f32 kViewHeight = 20.0F;
constexpr f32 kViewWidth = kViewHeight * 16.0F / 9.0F;
constexpr int kWarmUpFrames = 30;
constexpr int kMeasuredFrames = 200;

// Positions spread over the view, the same on every run.
class Spread {
public:
    [[nodiscard]] Vec2 next() {
        return {(m_unit(m_random) - 0.5F) * kViewWidth, (m_unit(m_random) - 0.5F) * kViewHeight};
    }

private:
    std::mt19937 m_random{434}; // NOLINT(bugprone-random-generator-seed): the same positions on every run
    std::uniform_real_distribution<f32> m_unit{0.0F, 1.0F};
};

void extractLights(u32 count) {
    scene::Scene level("bench");
    const ecs::Entity camera = level.spawn();
    level.add<scene::Transform>(camera);
    level.add<scene::Camera>(camera, scene::Camera{.projection = scene::Orthographic{.height = kViewHeight}});
    Spread spread;
    for (u32 i = 0; i < count; ++i) {
        const ecs::Entity light = level.spawn();
        level.add<scene::Transform>(light, scene::Transform{.position = {spread.next(), 0.0F}});
        level.add<scene::PointLight2D>(light, scene::PointLight2D{.radius = 1.0F, .flicker = 0.3F});
    }
    auto& extraction = level.world().resource<scene::RenderExtraction>();
    extraction.targetSize = kOutputSize;
    level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    level.run(ecs::Phase::PostUpdate);
    level.run(ecs::Phase::Extract);
    REQUIRE(extraction.packet.lights.size() == count);

    BENCHMARK(std::format("extract {} lights", count)) {
        level.run(ecs::Phase::Extract);
        return extraction.packet.lights.size();
    };
}

struct Times {
    f64 totalMs = 0.0;
    u32 samples = 0;
    [[nodiscard]] f64 average() const { return samples != 0 ? totalMs / samples : 0.0; }
};

} // namespace

TEST_CASE("2D lights: extraction", "[renderer][lights][!benchmark]") {
    extractLights(1'000);
    extractLights(5'000);
}

TEST_CASE("2D lights: GPU and CPU time of a 1080p frame", "[renderer][lights][!benchmark]") {
    engine::App app{{.title = "Teserra lights benchmark",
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

    renderer::FramePacket packet;
    packet.views.push_back(
        renderer::renderView(renderer::Camera{.projection = renderer::Orthographic{.height = kViewHeight}},
                             Mat4{1.0F}, kOutputSize));
    for (int y = -10; y < 10; ++y) {
        for (int x = -18; x < 18; ++x) {
            packet.sprites.push_back(
                {.world = scene::Transform{.position = {static_cast<f32>(x) + 0.5F,
                                                        static_cast<f32>(y) + 0.5F, 0.0F}}
                              .matrix(),
                 .size = {0.95F, 0.95F},
                 .tint = {.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 1.0F},
                 .texture = white});
        }
    }

    struct Case {
        const char* name;
        u32 lights;
        bool dark;
    };
    for (const Case each : {Case{"unlit", 0, false}, Case{"ambient only", 0, true},
                            Case{"1,000 lights", 1'000, true}, Case{"5,000 lights", 5'000, true}}) {
        packet.ambient = each.dark ? Color{.r = 0.05F, .g = 0.05F, .b = 0.08F, .a = 1.0F}
                                   : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        packet.lights.clear();
        Spread spread;
        for (u32 i = 0; i < each.lights; ++i) {
            packet.lights.push_back(
                {.position = {spread.next(), 0.0F}, .radius = 1.0F, .color = {0.4F, 0.3F, 0.2F}});
        }

        std::map<std::string, Times, std::less<>> gpu;
        Times cpu;
        u64 first = 0;
        u64 last = 0;
        const auto collect = [&] {
            device.forEachGpuTiming([&](const rhi::GpuTiming& timing) {
                if (timing.frame >= first && timing.frame < last) {
                    Times& times = gpu[std::string(timing.name)];
                    times.totalMs += static_cast<f64>(timing.durationNs()) / 1.0e6;
                    ++times.samples;
                }
            });
        };
        device.setGpuTiming(true);
        // The frames after the measured ones bring the last measured timings back.
        for (int frame = 0; frame < kWarmUpFrames + kMeasuredFrames + 8; ++frame) {
            if (frame == kWarmUpFrames) {
                first = device.frameNumber();
                last = first + kMeasuredFrames;
            }
            device.beginFrame();
            rhi::CommandList& commands = device.acquireCommandList();
            const auto start = std::chrono::steady_clock::now();
            app.renderer().render(packet, output, commands);
            device.submit(commands);
            const auto end = std::chrono::steady_clock::now();
            device.endFrame();
            if (frame >= kWarmUpFrames && frame < kWarmUpFrames + kMeasuredFrames) {
                cpu.totalMs += std::chrono::duration<f64, std::milli>(end - start).count();
                ++cpu.samples;
            }
            collect();
        }
        device.waitIdle();

        std::string report =
            std::format("{}: CPU record and submit {:.3f} ms; GPU", each.name, cpu.average());
        for (const auto& [name, times] : gpu) {
            report += std::format(" | {} {:.3f} ms ({} frames)", name, times.average(), times.samples);
        }
        WARN(report);
    }

    device.waitIdle();
    device.destroy(white);
    device.destroy(output.texture);
}
