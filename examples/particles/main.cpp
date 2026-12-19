// Particles (#409): three ParticleEmitters from the public API. An additive fountain arcs under gravity, a
// chimney puffs alpha-blended smoke that grows and fades, and a click bursts sparks where the mouse is,
// shaped by curves over life (#595): they flare, shrink, cool from white to red and slow down. A torch
// circles the middle with its flames in the world, so they trail behind; T switches them to the torch's own
// space, so they ride along. Sparks leave smoke where they die, and sparks and drops bounce off the floor
// (#595). The count of live particles is in the corner.
//
//   Click            a burst of sparks at the mouse
//   Space            hold to pause the fountain
//   T                the torch's flames: world space (trailing) or local space (riding along)
//   Esc              quit
//
//   teserra_particles                                  until Escape or close
//   teserra_particles --frames 120 --hidden-window     smoke run

#include <teserra/teserra.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <utility>
#include <vector>

using namespace teserra::prelude;

namespace {

constexpr f32 kViewHeight = 10.0F;

struct Counter {}; // the text with the particle count
struct Torch {};   // the circling emitter

} // namespace

TESERRA_COMPONENT(Counter, "Counter");
TESERRA_COMPONENT(Torch, "Torch");

namespace {

// A soft round dot, brightest at the center: every particle's image, tinted by its emitter.
std::vector<std::byte> softDot(u32 size) {
    std::vector<std::byte> texels;
    texels.reserve(usize{size} * size * 4);
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            const f32 half = static_cast<f32>(size) * 0.5F;
            const f32 dx = (static_cast<f32>(x) + 0.5F - half) / half;
            const f32 dy = (static_cast<f32>(y) + 0.5F - half) / half;
            const f32 falloff = std::max(0.0F, 1.0F - std::sqrt((dx * dx) + (dy * dy)));
            for (const u8 channel :
                 {u8{255}, u8{255}, u8{255}, static_cast<u8>(falloff * falloff * 255.0F)}) {
                texels.push_back(static_cast<std::byte>(channel));
            }
        }
    }
    return texels;
}

Entity addEmitter(Scene& level, Vec3 position, ParticleEmitter emitter) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = position});
    level.add<ParticleEmitter>(entity, std::move(emitter));
    return entity;
}

void circleTorch(SystemContext& ctx) {
    const auto t = static_cast<f32>(ctx.resource<const Time>().elapsedSeconds());
    for (auto [entity, transform, torch] : ctx.view<Transform, const Torch>()) {
        transform.position = {std::cos(t * 1.3F) * 2.5F, 0.5F + (std::sin(t * 1.3F) * 1.5F), 0.0F};
    }
}

void showCount(SystemContext& ctx) {
    usize live = 0;
    for (const auto& [entity, emitter] : ctx.view<const ParticleEmitter>()) {
        live += emitter.live().size();
    }
    for (auto [entity, text, counter] : ctx.view<Text, const Counter>()) {
        text.text = std::format("{} particles", live);
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    App app{{.title = "Teserra: particles", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    const std::vector<std::byte> texels = softDot(32);
    teserra::rhi::Device& device = app.device();
    const Asset<Texture> dot = app.assets().load<Texture>("particles://dot", [&] {
        return Texture::create(device, {32, 32}, texels, teserra::rhi::Format::Rgba8Srgb, "Dot");
    });
    if (!dot.isLoaded()) {
        return 1;
    }
    Scene& level = app.scenes().create("particles");
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = kViewHeight},
                                     .clearColor = {.r = 0.008F, .g = 0.008F, .b = 0.015F, .a = 1.0F}});

    const Entity fountain =
        addEmitter(level, {-5.5F, -4.5F, 0.0F},
                   ParticleEmitter{.texture = dot,
                                   .rate = 180.0F,
                                   .maxParticles = 600,
                                   .lifetime = 2.0F,
                                   .lifetimeJitter = 0.3F,
                                   .speed = 7.5F,
                                   .speedJitter = 1.0F,
                                   .direction = math::radians(80.0F),
                                   .spread = math::radians(18.0F),
                                   .gravity = {0.0F, -7.0F},
                                   .startSize = 0.35F,
                                   .endSize = 0.08F,
                                   .startColor = {.r = 0.4F, .g = 0.8F, .b = 1.0F, .a = 1.0F},
                                   .endColor = {.r = 0.1F, .g = 0.3F, .b = 1.0F, .a = 0.0F}});
    addEmitter(level, {5.5F, -4.0F, 0.0F},
               ParticleEmitter{.texture = dot,
                               .rate = 30.0F,
                               .lifetime = 3.5F,
                               .lifetimeJitter = 0.5F,
                               .speed = 1.0F,
                               .speedJitter = 0.3F,
                               .direction = math::radians(95.0F),
                               .spread = math::radians(30.0F),
                               .spawnArea = {0.3F, 0.0F},
                               .gravity = {0.15F, 0.1F}, // a light wind
                               .startSize = 0.5F,
                               .endSize = 2.4F,
                               .startColor = {.r = 0.55F, .g = 0.55F, .b = 0.6F, .a = 0.6F},
                               .endColor = {.r = 0.3F, .g = 0.3F, .b = 0.35F, .a = 0.0F},
                               .blend = teserra::scene::SpriteBlend::Alpha});
    const Entity torch =
        addEmitter(level, {0.0F, 0.5F, 0.0F},
                   ParticleEmitter{.texture = dot,
                                   .rate = 120.0F,
                                   .lifetime = 0.6F,
                                   .speed = 1.4F,
                                   .direction = math::radians(90.0F),
                                   .spread = math::radians(50.0F),
                                   .startSize = 0.45F,
                                   .endSize = 0.05F,
                                   .startColor = {.r = 1.0F, .g = 0.75F, .b = 0.25F, .a = 1.0F},
                                   .endColor = {.r = 1.0F, .g = 0.15F, .b = 0.0F, .a = 0.0F},
                                   .layer = 1});
    level.add<Torch>(torch);
    // Sparks wait at the origin with nothing to emit until a click moves them and asks for a burst. Their
    // size, color and speed follow curves over life.
    std::vector<CurveKey<f32>> sparkSize{{.time = 0.0F, .value = 0.1F, .ease = Ease::QuadOut},
                                         {.time = 0.15F, .value = 0.3F},
                                         {.time = 1.0F, .value = 0.0F}};
    std::vector<CurveKey<Color>> sparkColor{
        {.time = 0.0F, .value = {.r = 1.0F, .g = 1.0F, .b = 0.9F, .a = 1.0F}},
        {.time = 0.4F, .value = {.r = 1.0F, .g = 0.6F, .b = 0.15F, .a = 1.0F}},
        {.time = 1.0F, .value = {.r = 0.8F, .g = 0.1F, .b = 0.0F, .a = 0.0F}}};
    std::vector<CurveKey<f32>> sparkSpeed{{.time = 0.0F, .value = 1.0F, .ease = Ease::QuadIn},
                                          {.time = 1.0F, .value = 0.3F}};
    const Entity sparks = addEmitter(level, {0.0F, 0.0F, 0.0F},
                                     ParticleEmitter{.texture = dot,
                                                     .rate = 0.0F,
                                                     .maxParticles = 1024,
                                                     .lifetime = 0.9F,
                                                     .lifetimeJitter = 0.3F,
                                                     .speed = 5.0F,
                                                     .speedJitter = 2.5F,
                                                     .gravity = {0.0F, -6.0F},
                                                     .drag = 1.5F,
                                                     .sizeOverLife = std::move(sparkSize),
                                                     .colorOverLife = std::move(sparkColor),
                                                     .speedOverLife = std::move(sparkSpeed),
                                                     .layer = 2});
    // A sub-emitter (#595): where a spark dies, a wisp of smoke rises from it.
    const Entity smoke =
        addEmitter(level, {0.0F, 0.0F, 0.0F},
                   ParticleEmitter{.texture = dot,
                                   .rate = 0.0F,
                                   .maxParticles = 1024,
                                   .lifetime = 0.8F,
                                   .speed = 0.4F,
                                   .direction = math::radians(90.0F),
                                   .spread = math::radians(40.0F),
                                   .startSize = 0.12F,
                                   .endSize = 0.4F,
                                   .startColor = {.r = 0.5F, .g = 0.5F, .b = 0.55F, .a = 0.35F},
                                   .endColor = {.r = 0.4F, .g = 0.4F, .b = 0.45F, .a = 0.0F},
                                   .blend = teserra::scene::SpriteBlend::Alpha,
                                   .layer = 2});
    level.world().get<ParticleEmitter>(sparks).subEmitters = {
        {.emitter = smoke, .trigger = SubEmitterTrigger::Death, .count = 1}};
    // Collision (#595): the fountain's drops and the sparks bounce off a floor along the bottom of the view.
    constexpr u32 kFloorLayer = 1U << 1U;
    const Entity floor = level.spawn();
    level.add<Transform>(floor, Transform{.position = {0.0F, -(kViewHeight / 2.0F) - 0.5F, 0.0F}});
    level.add<Collider>(floor, Collider{.size = {40.0F, 1.0F}, .layer = kFloorLayer});
    level.world().get<ParticleEmitter>(sparks).collision = {
        .colliders = kFloorLayer, .bounce = 0.4F, .friction = 0.3F};
    level.world().get<ParticleEmitter>(fountain).collision = {
        .colliders = kFloorLayer, .bounce = 0.2F, .friction = 0.5F};

    const Entity counter = level.spawn();
    level.add<Transform>(counter, Transform{.position = {-8.6F, 4.6F, 0.0F}});
    level.add<Text>(counter,
                    Text{.text = "", .size = 0.35F, .pivot = {0.0F, 0.0F}, .layer = 10}); // hangs below
    level.add<Counter>(counter);
    const Entity help = level.spawn();
    level.add<Transform>(help, Transform{.position = {8.6F, 4.6F, 0.0F}});
    level.add<Text>(help, Text{.text = "Click: sparks   Space: pause fountain   T: torch space",
                               .size = 0.3F,
                               .align = TextAlign::Right,
                               .pivot = {1.0F, 0.0F},
                               .layer = 10});

    level.systems()
        .add(Phase::Update, "circle_torch", circleTorch)
        .writes<Transform>()
        .reads<Torch>()
        .readsResource<Time>();
    level.systems()
        .add(Phase::Update, "show_count", showCount)
        .reads<ParticleEmitter>()
        .writes<Text>()
        .reads<Counter>();

    const int exitCode =
        app.run(level, {.update = [&](App& running, f32) {
                    const Input& input = running.input();
                    if (input.wasPressed(Key::Escape)) {
                        running.quit();
                    }
                    World& world = level.world();
                    world.get<ParticleEmitter>(fountain).emitting = !input.isDown(Key::Space);
                    if (input.wasPressed(Key::T)) {
                        ParticleEmitter& flames = world.get<ParticleEmitter>(torch);
                        flames.localSpace = !flames.localSpace;
                        flames.particles.clear(); // their positions were in the other space
                    }
                    if (input.wasPressed(MouseButton::Left)) {
                        // The camera sits at the origin: map the window to its view.
                        const UVec2 size = running.window().windowSize();
                        const Vec2 mouse = input.mousePosition();
                        const f32 aspect = static_cast<f32>(size.x) / static_cast<f32>(size.y);
                        const Vec2 at{((mouse.x / static_cast<f32>(size.x)) - 0.5F) * kViewHeight * aspect,
                                      (0.5F - (mouse.y / static_cast<f32>(size.y))) * kViewHeight};
                        world.get<Transform>(sparks).position = {at, 0.0F};
                        world.get<ParticleEmitter>(sparks).burst(120);
                    }
                }});
    log::flush();
    return exitCode;
}
