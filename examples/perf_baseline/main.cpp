// Performance baseline (#581): one reference scene for as long as it takes to measure its frame times, and
// one line with the result. tools/scripts/run_perf_baseline.py runs the whole set and writes the table.
//
//   teserra_perf_baseline --scene sprites --count 10000       spinning sprites
//   teserra_perf_baseline --scene bodies --count 5000         bouncing colliders with a sprite each
//   teserra_perf_baseline --scene particles --count 50000     a fountain that keeps that many particles alive
//   teserra_perf_baseline --scene idle                        an empty scene: the cost of the loop itself
//
// Other flags: --warmup N (frames before the measurement, default 120), --warmup-seconds S (and at least this
// long, so particles reach their steady count; default 1, 5 for particles), --measure N (frames measured,
// default 600). Vsync is off, so a frame takes what the machine needs. The engine's own flags work too
// (--frames N cuts the run short, --hidden-window, --workers N).
//
// The last line on stdout is `PERF {...}`: the scene, the count and the frame times in milliseconds.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <format>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;

namespace {

struct Spinner {
    f32 speed = 1.0F; // radians per second
};

struct Body {
    Vec2 velocity{0.0F};
};

} // namespace

TESERRA_COMPONENT(Spinner, "Spinner");
TESERRA_COMPONENT(Body, "Body");

namespace {

constexpr f32 kViewHeight = 40.0F;
constexpr f32 kHalfWidth = 35.0F; // of the field the sprites and bodies fill
constexpr f32 kHalfHeight = 20.0F;
constexpr u64 kSeed = 20261212;

struct Options {
    std::string scene = "sprites";
    std::optional<u32> count;
    u32 warmup = 120;
    std::optional<f64> warmupSeconds;
    u32 measure = 600;
};

std::optional<u32> parseCount(std::string_view text) {
    u32 value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

// The value after `name` on the command line, if there is one.
std::optional<std::string_view> argumentAfter(const engine::CommandLine& args, std::string_view name) {
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) ==
            name) { // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            return std::string_view(
                args.argv[i + 1]); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        }
    }
    return std::nullopt;
}

Options readOptions(const engine::CommandLine& args) {
    Options options;
    if (const auto scene = argumentAfter(args, "--scene")) {
        options.scene = std::string(*scene);
    }
    if (const auto count = argumentAfter(args, "--count")) {
        options.count = parseCount(*count);
    }
    if (const auto warmup = argumentAfter(args, "--warmup")) {
        options.warmup = parseCount(*warmup).value_or(options.warmup);
    }
    if (const auto seconds = argumentAfter(args, "--warmup-seconds")) {
        if (const auto whole = parseCount(*seconds)) {
            options.warmupSeconds = static_cast<f64>(*whole);
        }
    }
    if (const auto measure = argumentAfter(args, "--measure")) {
        options.measure = parseCount(*measure).value_or(options.measure);
    }
    return options;
}

void spin(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, transform, spinner] : ctx.view<scene::Transform, const Spinner>()) {
        transform.setRotation2D(transform.rotation2D() + (spinner.speed * dt));
    }
}

// Bodies bounce inside the field.
void moveBodies(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, transform, body] : ctx.view<scene::Transform, Body>()) {
        Vec2 position = transform.position2D() + (body.velocity * dt);
        if (std::abs(position.x) > kHalfWidth) {
            body.velocity.x = -body.velocity.x;
            position.x = std::clamp(position.x, -kHalfWidth, kHalfWidth);
        }
        if (std::abs(position.y) > kHalfHeight) {
            body.velocity.y = -body.velocity.y;
            position.y = std::clamp(position.y, -kHalfHeight, kHalfHeight);
        }
        transform.setPosition2D(position);
    }
}

ecs::Entity addCamera(scene::Scene& level) {
    const ecs::Entity camera = level.spawn();
    level.add<scene::Transform>(camera);
    level.add<scene::Camera>(camera,
                             scene::Camera{.projection = scene::Orthographic{.height = kViewHeight},
                                           .clearColor = {.r = 0.04F, .g = 0.05F, .b = 0.08F, .a = 1.0F}});
    return camera;
}

// A 2 x 2 white texture, made in code: the scenes need no art files.
assets::Asset<renderer::Texture> whiteTexture(engine::App& app) {
    return app.assets().load<renderer::Texture>("perf://white", [&] {
        constexpr std::array<std::byte, 16> kWhite{
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return renderer::Texture::create(app.device(), {2, 2}, kWhite);
    });
}

Vec3 randomPosition(Random& random) {
    return {random.range(-kHalfWidth, kHalfWidth), random.range(-kHalfHeight, kHalfHeight), 0.0F};
}

void buildSprites(engine::App& app, scene::Scene& level, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    Random random{kSeed};
    for (u32 index = 0; index < count; ++index) {
        const ecs::Entity sprite = level.spawn();
        level.add<scene::Transform>(sprite, scene::Transform{.position = randomPosition(random)});
        level.add<scene::SpriteRenderer>(
            sprite, scene::SpriteRenderer{.texture = texture,
                                          .size = {0.4F, 0.4F},
                                          .tint = {.r = random.nextFloat(),
                                                   .g = random.nextFloat(),
                                                   .b = random.nextFloat(),
                                                   .a = 1.0F},
                                          .layer = static_cast<i16>(random.range(0, 3))});
        level.add<Spinner>(sprite, Spinner{.speed = random.range(-3.0F, 3.0F)});
    }
    level.systems()
        .add(ecs::Phase::Update, "spin", spin)
        .writes<scene::Transform>()
        .reads<Spinner>()
        .readsResource<scene::Time>();
}

void buildBodies(engine::App& app, scene::Scene& level, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    Random random{kSeed};
    for (u32 index = 0; index < count; ++index) {
        const ecs::Entity body = level.spawn();
        level.add<scene::Transform>(body, scene::Transform{.position = randomPosition(random)});
        level.add<scene::SpriteRenderer>(body,
                                         scene::SpriteRenderer{.texture = texture, .size = {0.5F, 0.5F}});
        level.add<scene::Collider>(body, scene::Collider{.size = {0.5F, 0.5F}});
        level.add<Body>(body, Body{.velocity = random.insideUnitCircle() * 4.0F});
    }
    level.systems()
        .add(ecs::Phase::Update, "move_bodies", moveBodies)
        .writes<scene::Transform>()
        .writes<Body>()
        .readsResource<scene::Time>();
}

void buildParticles(engine::App& app, scene::Scene& level, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    constexpr f32 kLifetime = 4.0F;
    const ecs::Entity fountain = level.spawn();
    level.add<scene::Transform>(fountain, scene::Transform{.position = {0.0F, -kHalfHeight + 2.0F, 0.0F}});
    level.add<scene::ParticleEmitter>(
        fountain, scene::ParticleEmitter{.texture = texture,
                                         .rate = static_cast<f32>(count) / kLifetime,
                                         .maxParticles = count,
                                         .lifetime = kLifetime,
                                         .speed = 18.0F,
                                         .speedJitter = 6.0F,
                                         .direction = math::radians(90.0F),
                                         .spread = math::radians(50.0F),
                                         .gravity = {0.0F, -9.0F},
                                         .startSize = 0.3F,
                                         .endSize = 0.1F,
                                         .startColor = {.r = 0.4F, .g = 0.8F, .b = 1.0F, .a = 1.0F},
                                         .endColor = {.r = 0.1F, .g = 0.3F, .b = 1.0F, .a = 0.0F}});
}

struct Summary {
    u32 frames = 0;
    f64 average = 0.0;
    f64 median = 0.0;
    f64 p99 = 0.0;
    f64 worst = 0.0;
};

// Frame times in milliseconds.
Summary summarize(std::vector<f64> frames) {
    Summary summary;
    summary.frames = static_cast<u32>(frames.size());
    if (frames.empty()) {
        return summary;
    }
    std::ranges::sort(frames);
    summary.average = std::accumulate(frames.begin(), frames.end(), 0.0) / static_cast<f64>(frames.size());
    summary.median = frames[frames.size() / 2];
    summary.p99 =
        frames[std::min(frames.size() - 1, static_cast<usize>(static_cast<f64>(frames.size()) * 0.99))];
    summary.worst = frames.back();
    return summary;
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    const engine::CommandLine args{argc, argv};
    const Options options = readOptions(args);
    engine::App app{
        {.title = "Teserra performance baseline", .windowSize = {1280, 720}, .vsync = false, .args = args}};
    if (!app.isInitialized()) {
        return 1;
    }

    scene::Scene& level = app.scenes().create("perf");
    addCamera(level);
    u32 count = 0;
    if (options.scene == "sprites") {
        count = options.count.value_or(10000);
        buildSprites(app, level, count);
    } else if (options.scene == "bodies") {
        count = options.count.value_or(5000);
        buildBodies(app, level, count);
    } else if (options.scene == "particles") {
        count = options.count.value_or(50000);
        buildParticles(app, level, count);
    } else if (options.scene != "idle") {
        TESERRA_LOG_ERROR(LogCategory::App, "Unknown scene '{}': sprites, bodies, particles or idle",
                          options.scene);
        return 2;
    }

    // The measurement starts after both the frames and the seconds of warmup: a particle scene needs its
    // particles' lifetime, and frames are short.
    const f64 warmupSeconds = options.warmupSeconds.value_or(options.scene == "particles" ? 5.0 : 1.0);
    std::vector<f64> frames;
    frames.reserve(options.measure);
    u64 seen = 0;
    f64 elapsed = 0.0;
    usize drawn = 0;
    const int exitCode =
        app.run(level, {.update = [&](engine::App& running, f32) {
                    const auto delta = static_cast<f64>(running.frameTimer().deltaSeconds());
                    elapsed += delta;
                    if (++seen <= options.warmup || elapsed < warmupSeconds) {
                        return;
                    }
                    frames.push_back(delta * 1000.0);
                    if (scene::Scene* active = running.scenes().active()) {
                        drawn = active->world().resource<scene::RenderExtraction>().packet.sprites.size();
                    }
                    if (frames.size() >= options.measure) {
                        running.quit();
                    }
                }});

    const Summary summary = summarize(std::move(frames));
    const std::string line = std::format(
        "PERF "
        "{{\"scene\":\"{}\",\"count\":{},\"warmup\":{},\"frames\":{},\"drawn\":{},\"avg_ms\":{:.4f},"
        "\"p50_ms\":{:.4f},\"p99_ms\":{:.4f},\"max_ms\":{:.4f}}}",
        options.scene, count, options.warmup, summary.frames, drawn, summary.average, summary.median,
        summary.p99, summary.worst);
    TESERRA_LOG_INFO(LogCategory::App, "{}", line);
    std::puts(line.c_str());
    return exitCode;
}
