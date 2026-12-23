// Particles (#408): 10,000 live particles in 20 emitters of 500, the cost of a frame's simulation
// (PostUpdate: transforms and particles) and of their extraction into sprite items, measured apart. Emission
// keeps the count steady (a 0.5 s lifetime at 1,000 a second per emitter). Run the Release build:
// `teserra_scene_bench "[particles]"`. The second case turns, swings and winds every particle (#457). The
// third runs the 20 emitters on the GPU path (ADR-0043): what the CPU still does for them, which must not
// grow with their particles (the budget is 5 µs an emitter).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>

using namespace teserra;
using namespace teserra::scene;

namespace {

enum class Kind : u8 {
    Plain,    // on the CPU
    Drifting, // on the CPU, and every particle also turns, swings and drifts with the wind
    Gpu,      // on the GPU path, with a pool cache on the null device: the CPU's share only
};

void measure(Kind kind) {
    const bool drifting = kind == Kind::Drifting;
    const bool gpu = kind == Kind::Gpu;
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const assets::Asset<renderer::Texture> texture = registry.load<renderer::Texture>("bench://white", [&] {
        const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return renderer::Texture::create(*device, {1, 1}, white, rhi::Format::Rgba8Srgb, "White");
    });
    Scene level("bench");
    const ecs::Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 40.0F}});
    ecs::Entity emitter{};
    for (int i = 0; i < 20; ++i) {
        emitter = level.spawn();
        level.add<Transform>(emitter, Transform{.position = {static_cast<f32>((i % 5) * 8) - 16.0F,
                                                             static_cast<f32>((i / 5) * 8) - 12.0F, 0.0F}});
        ParticleEmitter settings{.texture = texture,
                                 .rate = 1000.0F,
                                 .maxParticles = 500,
                                 .lifetime = 0.5F,
                                 .speed = 3.0F,
                                 .speedJitter = 1.0F,
                                 .gravity = {0.0F, -4.0F},
                                 .drag = 0.2F};
        if (gpu) {
            settings.simulation = ParticleSimulation::Gpu;
            settings.maxParticles = 50'000; // a million in all: the CPU's work must not see it
        }
        if (drifting) {
            settings.startAngleJitter = 3.0F;
            settings.angularVelocityJitter = 4.0F;
            settings.swayAmplitude = 0.4F;
            settings.windInfluence = 1.0F;
        }
        level.add<ParticleEmitter>(emitter, settings);
    }
    level.world().resource<Wind>().velocity = {1.0F, 0.0F};
    auto& extraction = level.world().resource<RenderExtraction>();
    extraction.targetSize = {1600U, 900U};
    renderer::GpuParticlePoolCache pools{*device};
    if (gpu) {
        extraction.gpuParticles = &pools;
    }
    const auto frame = [&] {
        level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
        level.run(ecs::Phase::PostUpdate);
    };
    for (int i = 0; i < 60; ++i) { // a second: every emitter full
        frame();
        level.run(ecs::Phase::Extract);
    }
    if (gpu) {
        REQUIRE(extraction.packet.gpuParticles.size() == 20);
        REQUIRE(extraction.packet.sprites.empty());
    } else {
        REQUIRE(extraction.packet.sprites.size() >= 9'500);
    }

    BENCHMARK("simulate (PostUpdate)") {
        frame();
        return level.world().get<ParticleEmitter>(emitter).live().size();
    };
    BENCHMARK("extract") {
        level.run(ecs::Phase::Extract);
        return extraction.packet.sprites.size() + extraction.packet.gpuParticles.size();
    };
}

} // namespace

TEST_CASE("Particles: 10,000 live in 20 emitters", "[scene][particles][!benchmark]") {
    measure(Kind::Plain);
}

TEST_CASE("Particles: 10,000 turning and swaying in the wind", "[scene][particles][!benchmark]") {
    measure(Kind::Drifting);
}

TEST_CASE("Particles: 20 emitters on the GPU path, the CPU's share", "[scene][particles][gpu][!benchmark]") {
    measure(Kind::Gpu);
}
