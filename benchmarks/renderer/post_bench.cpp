// Post-processing (#435): the GPU time of each effect over a 1920 x 1080 frame, from the timer queries of its
// debug group, with an LDR scene target and with an HDR one (tone mapped by the composite). Needs a GPU.
// Run the Release build: `teserra_renderer_bench "[post]"`.

#include <teserra/core/types.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/gpu_timing.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <string>

using namespace teserra;

namespace {

constexpr UVec2 kOutputSize{1920U, 1080U};
constexpr f32 kViewHeight = 20.0F;
constexpr int kWarmUpFrames = 30;
constexpr int kMeasuredFrames = 200;

struct Times {
    f64 totalMs = 0.0;
    u32 samples = 0;
    [[nodiscard]] f64 average() const { return samples != 0 ? totalMs / samples : 0.0; }
};

} // namespace

TEST_CASE("Post-processing: GPU time of each effect at 1080p", "[renderer][post][!benchmark]") {
    engine::App app{{.title = "Teserra post-processing benchmark",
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
            // Every seventh one is bright enough to bloom.
            const f32 value = (x + y) % 7 == 0 ? 1.0F : 0.3F;
            packet.sprites.push_back(
                {.world = scene::Transform{.position = {static_cast<f32>(x) + 0.5F,
                                                        static_cast<f32>(y) + 0.5F, 0.0F}}
                              .matrix(),
                 .size = {0.95F, 0.95F},
                 .tint = {.r = value, .g = value, .b = value, .a = 1.0F},
                 .texture = white});
        }
    }

    struct Case {
        const char* name;
        bool hdr;
        bool bloom;
        bool grade;
        bool vignette;
        bool lens = false;
    };
    for (const Case each :
         {Case{"LDR, no effects", false, false, false, false},
          Case{"HDR, no effects", true, false, false, false}, Case{"HDR, bloom", true, true, false, false},
          Case{"HDR, color grade", true, false, true, false}, Case{"HDR, vignette", true, false, false, true},
          Case{"LDR, lens", false, false, false, false, true}, Case{"HDR, all", true, true, true, true, true},
          Case{"LDR, all", false, true, true, true, true}}) {
        app.renderer().setSceneTarget({.hdr = each.hdr});
        packet.post = {};
        packet.post.bloom = {.enabled = each.bloom, .threshold = 0.8F};
        packet.post.colorGrade = {.enabled = each.grade, .saturation = 0.8F};
        packet.post.vignette.enabled = each.vignette;
        // Every source at once, over a good part of the picture.
        if (each.lens) {
            packet.post.aberration = {.enabled = true, .offset = 4.0F};
            packet.post.distortion.enabled = true;
            for (u32 i = 0; i < renderer::kMaxShockwaves; ++i) {
                packet.post.distortion.shockwaves[i] = {
                    .center = {0.2F + (0.2F * static_cast<f32>(i)), 0.5F}, .radius = 0.2F, .strength = 8.0F};
            }
            for (u32 i = 0; i < renderer::kMaxHeatHazes; ++i) {
                packet.post.distortion.hazes[i] = {.center = {0.25F + (0.25F * static_cast<f32>(i)), 0.3F},
                                                   .radius = 0.2F,
                                                   .strength = 3.0F};
            }
        }

        std::map<std::string, Times, std::less<>> gpu;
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
            app.renderer().render(packet, output, commands);
            device.submit(commands);
            device.endFrame();
            collect();
        }
        device.waitIdle();

        std::string report = std::format("{}: GPU", each.name);
        for (const auto& [name, times] : gpu) {
            report += std::format(" | {} {:.3f} ms ({} frames)", name, times.average(), times.samples);
        }
        WARN(report);
    }

    device.waitIdle();
    device.destroy(white);
    device.destroy(output.texture);
}
