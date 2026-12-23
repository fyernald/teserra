// Performance baseline (#581): one reference scene for as long as it takes to measure its frame times, and
// one line with the result. tools/scripts/run_perf_baseline.py runs the whole set and writes the table.
//
//   teserra_perf_baseline --scene sprites --count 10000       spinning sprites
//   teserra_perf_baseline --scene bodies --count 5000         bouncing colliders with a sprite each
//   teserra_perf_baseline --scene particles --count 50000     a fountain that keeps that many particles alive
//   teserra_perf_baseline --scene gpu_particles --count 1000000   the same on the GPU, at 1920 x 1080
//   teserra_perf_baseline --scene tilemap --count 1024        a two-layer map that many tiles across, panned
//   teserra_perf_baseline --scene ui --count 500              buttons, bars, sliders and labels on the screen
//   teserra_perf_baseline --scene lights --count 1000         flickering lights over a dark ground
//   teserra_perf_baseline --scene combined --count 10000      all of them at once, as in a busy game frame
//   teserra_perf_baseline --scene idle                        an empty scene: the cost of the loop itself
//
// Other flags: --warmup N (frames before the measurement, default 120), --warmup-seconds S (and at least this
// long, so particles reach their steady count; default 1, 5 with particles), --measure N (frames measured,
// default 600). Vsync is off, so a frame takes what the machine needs. The engine's own flags work too
// (--frames N cuts the run short, --hidden-window, --workers N).
//
// The last line on stdout is `PERF {...}`: the scene, the count, what was drawn (sprites, tiles, UI quads,
// lights or GPU particle slots, as the scene has them) and the frame times in milliseconds.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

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
#include <utility>
#include <vector>

using namespace teserra;

namespace {

struct Spinner {
    f32 speed = 1.0F; // radians per second
};

// Moves, and bounces inside [-bounds, bounds] on each axis.
struct Body {
    Vec2 velocity{0.0F};
    Vec2 bounds{0.0F};
};

} // namespace

TESERRA_COMPONENT(Spinner, "Spinner");
TESERRA_COMPONENT(Body, "Body");

namespace {

constexpr f32 kViewHeight = 40.0F;
constexpr f32 kHalfWidth = 35.0F; // of the field the sprites and bodies fill
constexpr f32 kHalfHeight = 20.0F;
constexpr Vec2 kField{kHalfWidth, kHalfHeight};
constexpr u64 kSeed = 20261212;
constexpr f32 kParticleLifetime = 4.0F; // seconds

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

void moveBodies(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, transform, body] : ctx.view<scene::Transform, Body>()) {
        Vec2 position = transform.position2D() + (body.velocity * dt);
        if (std::abs(position.x) > body.bounds.x) {
            body.velocity.x = -body.velocity.x;
            position.x = std::clamp(position.x, -body.bounds.x, body.bounds.x);
        }
        if (std::abs(position.y) > body.bounds.y) {
            body.velocity.y = -body.velocity.y;
            position.y = std::clamp(position.y, -body.bounds.y, body.bounds.y);
        }
        transform.setPosition2D(position);
    }
}

void addBodyMovement(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "move_bodies", moveBodies)
        .writes<scene::Transform>()
        .writes<Body>()
        .readsResource<scene::Time>();
}

// Progress bars drain and fill again, so their fill and trail change every frame.
void drainBars(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, bar] : ctx.view<scene::UiProgressBar>()) {
        bar.value = bar.value > 0.05F ? bar.value - (0.4F * dt) : 1.0F;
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

// Four tiles of 8 x 8 texels in a 16 x 16 texture, each a color of its own, made in code.
assets::Asset<scene::Tileset> tileset(engine::App& app) {
    constexpr u32 kSide = 16;
    constexpr u32 kCell = 8;
    const assets::Asset<renderer::Texture> texture =
        app.assets().load<renderer::Texture>("perf://tiles", [&] {
            std::vector<std::byte> texels(usize{kSide} * kSide * 4);
            for (u32 y = 0; y < kSide; ++y) {
                for (u32 x = 0; x < kSide; ++x) {
                    const u32 tile = ((y / kCell) * 2) + (x / kCell);
                    const usize at = ((usize{y} * kSide) + x) * 4;
                    texels[at] = static_cast<std::byte>(60 + (tile * 40));
                    texels[at + 1] = static_cast<std::byte>(140 - (tile * 20));
                    texels[at + 2] = std::byte{90};
                    texels[at + 3] = std::byte{255};
                }
            }
            return renderer::Texture::create(app.device(), {kSide, kSide}, texels);
        });
    return app.assets().load<scene::Tileset>("perf://tileset", [&] {
        return scene::Tileset::grid(texture, {.cellSize = {kCell, kCell}, .count = 4});
    });
}

Vec3 randomPosition(Random& random) {
    return {random.range(-kHalfWidth, kHalfWidth), random.range(-kHalfHeight, kHalfHeight), 0.0F};
}

Color randomColor(Random& random) {
    return {.r = random.nextFloat(), .g = random.nextFloat(), .b = random.nextFloat(), .a = 1.0F};
}

// Every builder below fills `level` with a reference scene of `count` things around `camera`.

void buildIdle(engine::App& /*app*/, scene::Scene& /*level*/, ecs::Entity /*camera*/, u32 /*count*/) {
}

void buildSprites(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    Random random{kSeed};
    for (u32 index = 0; index < count; ++index) {
        const ecs::Entity sprite = level.spawn();
        level.add<scene::Transform>(sprite, scene::Transform{.position = randomPosition(random)});
        level.add<scene::SpriteRenderer>(
            sprite, scene::SpriteRenderer{.texture = texture,
                                          .size = {0.4F, 0.4F},
                                          .tint = randomColor(random),
                                          .layer = static_cast<i16>(random.range(0, 3))});
        level.add<Spinner>(sprite, Spinner{.speed = random.range(-3.0F, 3.0F)});
    }
    level.systems()
        .add(ecs::Phase::Update, "spin", spin)
        .writes<scene::Transform>()
        .reads<Spinner>()
        .readsResource<scene::Time>();
}

void buildBodies(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    Random random{kSeed};
    for (u32 index = 0; index < count; ++index) {
        const ecs::Entity body = level.spawn();
        level.add<scene::Transform>(body, scene::Transform{.position = randomPosition(random)});
        level.add<scene::SpriteRenderer>(body,
                                         scene::SpriteRenderer{.texture = texture, .size = {0.5F, 0.5F}});
        level.add<scene::Collider>(body, scene::Collider{.size = {0.5F, 0.5F}});
        level.add<Body>(body, Body{.velocity = random.insideUnitCircle() * 4.0F, .bounds = kField});
    }
    addBodyMovement(level);
}

void buildParticles(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    const ecs::Entity fountain = level.spawn();
    level.add<scene::Transform>(fountain, scene::Transform{.position = {0.0F, -kHalfHeight + 2.0F, 0.0F}});
    level.add<scene::ParticleEmitter>(
        fountain, scene::ParticleEmitter{.texture = texture,
                                         .rate = static_cast<f32>(count) / kParticleLifetime,
                                         .maxParticles = count,
                                         .lifetime = kParticleLifetime,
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

// The fountain of buildParticles() on the GPU (ADR-0043): small additive sparks, a few pixels each at
// 1920 x 1080, that keep `count` alive. It uses only what the GPU path has, so it never falls back to the
// CPU.
void buildGpuParticles(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    const ecs::Entity fountain = level.spawn();
    level.add<scene::Transform>(fountain, scene::Transform{.position = {0.0F, -kHalfHeight + 2.0F, 0.0F}});
    scene::ParticleEmitter emitter{.texture = texture,
                                   .rate = static_cast<f32>(count) / kParticleLifetime,
                                   .maxParticles = count,
                                   .lifetime = kParticleLifetime,
                                   .speed = 18.0F,
                                   .speedJitter = 6.0F,
                                   .direction = math::radians(90.0F),
                                   .spread = math::radians(50.0F),
                                   .gravity = {0.0F, -9.0F},
                                   .startSize = 0.12F,
                                   .endSize = 0.04F,
                                   .startColor = {.r = 0.4F, .g = 0.8F, .b = 1.0F, .a = 0.6F},
                                   .endColor = {.r = 0.1F, .g = 0.3F, .b = 1.0F, .a = 0.0F}};
    emitter.simulation = scene::ParticleSimulation::Gpu;
    level.add<scene::ParticleEmitter>(fountain, std::move(emitter));
}

// A map of `side` x `side` tiles of one world unit around the origin, under the sprites: a full ground layer,
// and decor on about one tile in seven. Returns the map's half size.
Vec2 addTilemap(engine::App& app, scene::Scene& level, u32 side) {
    Random random{kSeed};
    scene::Tilemap map;
    // addLayer() references are valid until the next addLayer(): add both, then take them.
    map.addLayer("ground");
    map.addLayer("decor");
    scene::TilemapLayer& ground = map.layers[0];
    scene::TilemapLayer& decor = map.layers[1];
    const i32 first = -static_cast<i32>(side / 2);
    const i32 last = first + static_cast<i32>(side);
    for (i32 y = first; y < last; ++y) {
        for (i32 x = first; x < last; ++x) {
            ground.setTile({x, y}, static_cast<scene::TileId>(random.range(1, 2)));
            if (random.chance(1.0F / 7.0F)) {
                decor.setTile({x, y}, static_cast<scene::TileId>(random.range(3, 4)));
            }
        }
    }
    const ecs::Entity tiles = level.spawn();
    level.add<scene::Transform>(tiles);
    level.add<scene::Tilemap>(tiles, std::move(map));
    level.add<scene::TilemapRenderer>(tiles, scene::TilemapRenderer{.tileset = tileset(app), .layer = -10});
    return Vec2{static_cast<f32>(side) * 0.5F};
}

// The camera pans over the map and bounces at its edges, so chunks come into view and leave it as they do
// under a game's camera.
void buildTilemap(engine::App& app, scene::Scene& level, ecs::Entity camera, u32 count) {
    const Vec2 halfMap = addTilemap(app, level, count);
    const Vec2 halfView{kViewHeight * 0.5F * 16.0F / 9.0F, kViewHeight * 0.5F};
    const Vec2 bounds{std::max(halfMap.x - halfView.x, 0.0F), std::max(halfMap.y - halfView.y, 0.0F)};
    level.add<Body>(camera, Body{.velocity = {9.0F, 5.0F}, .bounds = bounds});
    addBodyMovement(level);
}

// Widgets in a grid that fills the screen: buttons with a label, progress bars that drain, sliders and labels
// alone, in turn.
void buildUi(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    if (count == 0) {
        return;
    }
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    const Vec2 screen{1280.0F, 720.0F}; // UI units of a 16:9 screen
    const auto columns =
        static_cast<u32>(std::ceil(std::sqrt(static_cast<f32>(count) * screen.x / screen.y)));
    const u32 rows = (count + columns - 1) / columns;
    const Vec2 cell{screen.x / static_cast<f32>(columns), screen.y / static_cast<f32>(rows)};
    constexpr f32 kGap = 2.0F;
    const Vec2 size{std::max(cell.x - (2.0F * kGap), 1.0F), std::max(cell.y - (2.0F * kGap), 1.0F)};
    for (u32 index = 0; index < count; ++index) {
        const u32 column = index % columns;
        const u32 row = index / columns;
        const Vec2 corner{static_cast<f32>(column) * cell.x, static_cast<f32>(row) * cell.y};
        const ecs::Entity widget = level.spawn();
        level.add<scene::UiRect>(widget, scene::UiRect::anchored({0.0F, 0.0F}, corner + Vec2{kGap}, size));
        level.add<scene::SpriteRenderer>(
            widget,
            scene::SpriteRenderer{.texture = texture, .tint = {.r = 0.2F, .g = 0.22F, .b = 0.3F, .a = 1.0F}});
        const u32 kind = index % 4;
        if (kind == 0 || kind == 2) {
            level.add<scene::UiButton>(widget);
        }
        if (kind == 1) {
            level.add<scene::UiProgressBar>(
                widget, scene::UiProgressBar{.value = static_cast<f32>(index % 10) / 10.0F});
        }
        if (kind == 2) {
            level.add<scene::UiSlider>(widget);
        }
        if (kind == 0 || kind == 3) {
            level.add<scene::Text>(widget, scene::Text{.text = std::format("Widget {}", index),
                                                       .size = std::min(size.y * 0.5F, 24.0F),
                                                       .align = scene::TextAlign::Center,
                                                       .pivot = {0.5F, 0.5F}});
        }
    }
    level.systems()
        .add(ecs::Phase::Update, "drain_bars", drainBars)
        .writes<scene::UiProgressBar>()
        .readsResource<scene::Time>();
}

// Flickering lights over a grey ground in the dark.
void buildLights(engine::App& app, scene::Scene& level, ecs::Entity /*camera*/, u32 count) {
    const assets::Asset<renderer::Texture> texture = whiteTexture(app);
    constexpr f32 kGroundTile = 2.0F;
    const auto columns = static_cast<i32>(2.0F * kHalfWidth / kGroundTile);
    const auto rows = static_cast<i32>(2.0F * kHalfHeight / kGroundTile);
    for (i32 row = 0; row < rows; ++row) {
        for (i32 column = 0; column < columns; ++column) {
            const Vec3 center{-kHalfWidth + ((static_cast<f32>(column) + 0.5F) * kGroundTile),
                              -kHalfHeight + ((static_cast<f32>(row) + 0.5F) * kGroundTile), 0.0F};
            const ecs::Entity ground = level.spawn();
            level.add<scene::Transform>(ground, scene::Transform{.position = center});
            level.add<scene::SpriteRenderer>(
                ground, scene::SpriteRenderer{.texture = texture,
                                              .size = Vec2{kGroundTile},
                                              .tint = {.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F},
                                              .layer = -1});
        }
    }
    level.world().resource<scene::AmbientLight>().color = {.r = 0.05F, .g = 0.05F, .b = 0.1F, .a = 1.0F};
    Random random{kSeed};
    for (u32 index = 0; index < count; ++index) {
        const ecs::Entity light = level.spawn();
        level.add<scene::Transform>(light, scene::Transform{.position = randomPosition(random)});
        level.add<scene::PointLight2D>(light, scene::PointLight2D{.color = randomColor(random),
                                                                  .radius = random.range(1.5F, 4.0F),
                                                                  .flicker = 0.3F});
    }
}

// A busy game frame: `count` sprites and particles, a quarter as many bodies, a twentieth as many lights and
// a fiftieth as many widgets, over a map of 128 x 128 tiles that the camera does not pan.
void buildCombined(engine::App& app, scene::Scene& level, ecs::Entity camera, u32 count) {
    addTilemap(app, level, 128);
    buildSprites(app, level, camera, count);
    buildBodies(app, level, camera, count / 4);
    buildParticles(app, level, camera, count);
    buildLights(app, level, camera, std::max(count / 20, 1U));
    buildUi(app, level, camera, std::max(count / 50, 1U));
}

usize spritesDrawn(const renderer::FramePacket& packet) {
    return packet.sprites.size();
}

usize tilesDrawn(const renderer::FramePacket& packet) {
    usize tiles = 0;
    for (const renderer::TilemapChunkDrawItem& chunk : packet.tilemapChunks) {
        tiles += chunk.quadCount;
    }
    return tiles;
}

usize uiQuadsDrawn(const renderer::FramePacket& packet) {
    return packet.uiSprites.size();
}

usize lightsDrawn(const renderer::FramePacket& packet) {
    return packet.lights.size();
}

// The slots of the GPU pools drawn: only the GPU knows how many of them are alive.
usize gpuParticleSlotsDrawn(const renderer::FramePacket& packet) {
    usize slots = 0;
    for (const renderer::GpuParticleDrawItem& item : packet.gpuParticles) {
        slots += item.pool != nullptr ? item.pool->capacity() : 0;
    }
    return slots;
}

// A reference scene: how to build it, its count when --count is not given, its warmup in seconds, what its
// `drawn` counts and the size of its window.
struct ReferenceScene {
    std::string_view name;
    u32 defaultCount = 0;
    f64 warmupSeconds = 1.0;
    void (*build)(engine::App&, scene::Scene&, ecs::Entity camera, u32 count) = buildIdle;
    usize (*drawn)(const renderer::FramePacket&) = spritesDrawn;
    UVec2 window{1280U, 720U};
};

// Scenes with particles warm up for the particles' lifetime and more, so their count is steady.
constexpr f64 kParticleWarmup = static_cast<f64>(kParticleLifetime) + 1.0;

constexpr std::array kScenes{
    ReferenceScene{.name = "idle"},
    ReferenceScene{.name = "sprites", .defaultCount = 10000, .build = buildSprites},
    ReferenceScene{.name = "bodies", .defaultCount = 5000, .build = buildBodies},
    ReferenceScene{.name = "particles",
                   .defaultCount = 50000,
                   .warmupSeconds = kParticleWarmup,
                   .build = buildParticles},
    ReferenceScene{.name = "gpu_particles",
                   .defaultCount = 1'000'000,
                   .warmupSeconds = kParticleWarmup,
                   .build = buildGpuParticles,
                   .drawn = gpuParticleSlotsDrawn,
                   .window = {1920U, 1080U}},
    ReferenceScene{.name = "tilemap", .defaultCount = 1024, .build = buildTilemap, .drawn = tilesDrawn},
    ReferenceScene{.name = "ui", .defaultCount = 500, .build = buildUi, .drawn = uiQuadsDrawn},
    ReferenceScene{.name = "lights", .defaultCount = 1000, .build = buildLights, .drawn = lightsDrawn},
    ReferenceScene{
        .name = "combined", .defaultCount = 10000, .warmupSeconds = kParticleWarmup, .build = buildCombined},
};

const ReferenceScene* findScene(std::string_view name) {
    const auto found = std::ranges::find(kScenes, name, &ReferenceScene::name);
    return found == kScenes.end() ? nullptr : &*found;
}

std::string sceneNames() {
    std::string names;
    for (const ReferenceScene& reference : kScenes) {
        if (!names.empty()) {
            names += ", ";
        }
        names += reference.name;
    }
    return names;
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
    const ReferenceScene* const reference = findScene(options.scene);
    if (reference == nullptr) {
        TESERRA_LOG_ERROR(LogCategory::App, "Unknown scene '{}': {}", options.scene, sceneNames());
        return 2;
    }
    engine::App app{{.title = "Teserra performance baseline",
                     .windowSize = reference->window,
                     .vsync = false,
                     .args = args}};
    if (!app.isInitialized()) {
        return 1;
    }

    scene::Scene& level = app.scenes().create("perf");
    const ecs::Entity camera = addCamera(level);
    const u32 count = options.count.value_or(reference->defaultCount);
    reference->build(app, level, camera, count);

    // The measurement starts after both the frames and the seconds of warmup: frames are short.
    const f64 warmupSeconds = options.warmupSeconds.value_or(reference->warmupSeconds);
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
                        drawn = reference->drawn(active->world().resource<scene::RenderExtraction>().packet);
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
