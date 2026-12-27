// The weather over the island (#465), drawn with the engine's pixel-art 2D lights, particles and color grade:
// at night the ambient light sinks and lanterns light the bearer, chests and ready mines; rain falls from a
// darkened sky over a cold, washed-out island; a gale carries dust and leaves across under a dusty cast.

#include <teserra/scene/lights.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/post_process.hpp>

#include "combat.hpp"

namespace lantern {

/// The emitters that fall or blow around the camera.
struct Precipitation {
    Weather of = Weather::Rain;
    /// Particles a second at its fullest.
    teserra::f32 rate = 0.0F;
};
/// A light that only shines at night.
struct NightLight {
    teserra::f32 intensity = 1.0F;
    /// How much of its intensity it loses a second; 0 is steady.
    teserra::f32 fade = 0.0F;
};
/// A dark pool that only shows at night (addNightShade).
struct NightShade {};

/// The sky's own state (a world resource).
struct Forecast {
    /// The demo's wait before it shows a weather no chief brought.
    teserra::f32 calm = 3.0F;
    /// Whether a chief brought this weather, so that its fall clears it.
    bool chiefs = false;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Precipitation, "LanternPrecipitation");
TESERRA_COMPONENT(lantern::NightLight, "LanternNightLight");
TESERRA_COMPONENT(lantern::NightShade, "LanternNightShade");
TESERRA_COMPONENT(lantern::Forecast, "LanternForecast");

namespace lantern {

using namespace teserra::prelude;
namespace ecs = teserra::ecs;
namespace scene = teserra::scene;

namespace {

/// What the ambient light is under each weather, linear; clear is white, which draws as if unlit.
constexpr std::array<Color, static_cast<usize>(Weather::Count)> kSkies{{
    {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
    {.r = 0.04F, .g = 0.058F, .b = 0.17F, .a = 1.0F}, // near black: the lights make the picture (#436)
    {.r = 0.4F, .g = 0.48F, .b = 0.66F, .a = 1.0F},
    {.r = 1.0F, .g = 0.86F, .b = 0.62F, .a = 1.0F},
}};
constexpr Vec2 kBreeze{0.22F, 0.0F};
constexpr Vec2 kGale{4.5F, 0.5F};
constexpr f32 kRainPerSecond = 420.0F;
constexpr f32 kLeavesPerSecond = 80.0F;
constexpr f32 kGustsPerSecond = 28.0F;
constexpr f32 kDemoCalmSeconds = 3.0F;
/// How dark the pool around a Goblin Chief is at its middle.
constexpr f32 kShadeStrength = 0.75F;

/// Starts the weather a chief just brought, or the demo's next one, and clears it in time.
void turnSky(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    Forecast& forecast = ctx.resource<Forecast>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const bool chiefCame = state.weatherDue;
    state.weatherDue = false;
    if (state.forcedWeather != Weather::Clear) {
        // A stress run holds one weather, to measure it.
        if (state.sky.now != state.forcedWeather || state.sky.left < balance::kWeatherSeconds * 0.5F) {
            const f32 shade = state.sky.now == state.forcedWeather ? state.sky.shade : 0.0F;
            state.sky.start(state.forcedWeather, balance::kWeatherSeconds);
            state.sky.shade = shade;
        }
        state.lastWeather = state.forcedWeather; // the chiefs' attacks go by it
        state.sky.tick(dt, false);
        return;
    }
    // The demo also shows weathers on its own, so that all three come in a short run.
    forecast.calm -= state.autoplay && state.sky.now == Weather::Clear ? dt : 0.0F;
    if (chiefCame || (state.autoplay && state.sky.now == Weather::Clear && forecast.calm <= 0.0F)) {
        // The demo takes them in turn; a round leaves it to chance, never the same twice.
        state.lastWeather = state.autoplay ? static_cast<Weather>(1 + (state.weathers % 3))
                                           : nextWeather(state.lastWeather, state.random());
        ++state.weathers;
        state.sky.start(state.lastWeather,
                        chiefCame ? balance::kWeatherSeconds : balance::kDemoWeatherSeconds);
        forecast = {.calm = kDemoCalmSeconds, .chiefs = chiefCame};
        if (state.autoplay) {
            TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush weather: {} at {:.0f} s{}",
                             kWeathers[static_cast<usize>(state.lastWeather)].arrives, state.seconds,
                             chiefCame ? ", with a chief" : "");
        }
        playSound(ctx, state, ctx.resource<const Art>().rareOffer, 0.8F);
    }
    const bool wasUp = state.sky.now != Weather::Clear;
    // The chief's handle is cleared when it falls; its components only exist from the next frame on.
    state.sky.tick(dt, forecast.chiefs && state.lord == ecs::Entity{});
    if (state.autoplay && wasUp && state.sky.now == Weather::Clear) {
        TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush weather: clear at {:.0f} s", state.seconds);
    }
}

void drawSky(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const Sky& sky = state.sky;
    const Color& under = kSkies[static_cast<usize>(sky.now)];
    scene::AmbientLight& ambient = ctx.resource<scene::AmbientLight>();
    const auto toward = [&](f32 value) { return 1.0F + ((value - 1.0F) * sky.shade); };
    ambient.color = {.r = toward(under.r), .g = toward(under.g), .b = toward(under.b), .a = 1.0F};
    // Written every frame, so that a clear sky (a new run, the title) never keeps a weather's look. Only the
    // values: whether the grade runs is the debug UI's to switch.
    const SkyLook look = lookUnder(sky.now, sky.shade);
    scene::ColorGrade& grade = ctx.resource<scene::PostProcess>().colorGrade;
    grade.saturation = look.saturation;
    grade.contrast = look.contrast;
    grade.tint = look.tint;
    const Art& art = ctx.resource<const Art>();
    static_cast<void>(art.fog.edit().set("strength", look.fog));
    static_cast<void>(art.clouds.edit().set("strength", cloudsUnder(sky.shade)));
    const Sway sway = swayUnder(sky.now, sky.shade);
    for (const auto& plant : art.sway) {
        static_cast<void>(plant.edit().set("calm", sway.calm));
        static_cast<void>(plant.edit().set("gale", sway.gale));
    }
    scene::Wind& wind = ctx.resource<scene::Wind>();
    const f32 gale = sky.is(Weather::Wind) ? sky.shade : 0.0F;
    wind.velocity = kBreeze + ((kGale - kBreeze) * gale);
    for (auto [entity, emitter, precipitation] : ctx.view<scene::ParticleEmitter, const Precipitation>()) {
        const f32 share = sky.is(precipitation.of) && state.phase != RoundPhase::Title ? sky.shade : 0.0F;
        emitter.rate = share * precipitation.rate;
    }
    const f32 night = sky.is(Weather::Night) ? sky.shade : 0.0F;
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, light, lantern] : ctx.view<scene::PointLight2D, NightLight>()) {
        lantern.intensity = std::max(0.0F, lantern.intensity - (lantern.fade * dt));
        light.visible = night > 0.0F && lantern.intensity > 0.0F;
        light.intensity = night * lantern.intensity;
    }
    for (auto [entity, sprite, shade] : ctx.view<scene::SpriteRenderer, const NightShade>()) {
        sprite.visible = night > 0.0F;
        sprite.tint.a = night * kShadeStrength;
    }
    if (scene::PointLight2D* bearer = ctx.tryGet<scene::PointLight2D>(state.player)) {
        bearer->radius = lanternRadius(state.pickupRadius / balance::kPickupRadius);
        bearer->color = lanternColor(state.lantern); // the one chosen on the title screen (#443)
    }
}

/// A night light as it is added: dark until night falls.
scene::PointLight2D lanternLight(f32 radius, Color color) {
    return {.color = color, .radius = radius, .falloff = 1.4F, .flicker = 0.12F, .visible = false};
}

} // namespace

void addNightLight(ecs::World& world, ecs::Entity entity, f32 radius, Color color, f32 intensity) {
    world.add<scene::PointLight2D>(entity, lanternLight(radius, color));
    world.add<NightLight>(entity, NightLight{.intensity = intensity});
}

void addNightLight(ecs::Commands& commands, ecs::Entity entity, f32 radius, Color color, f32 intensity,
                   f32 fade) {
    // A pooled entity has the light of its last life.
    commands.set<scene::PointLight2D>(entity, lanternLight(radius, color));
    commands.set<NightLight>(entity, NightLight{.intensity = intensity, .fade = fade});
}

void removeNightLight(ecs::Commands& commands, ecs::Entity entity) {
    commands.removeIfPresent<scene::PointLight2D>(entity);
    commands.removeIfPresent<NightLight>(entity);
}

void addNightShade(ecs::Commands& commands, ecs::Entity owner, const Art& art, f32 size) {
    const ecs::Entity shade = commands.create();
    commands.add<scene::Transform>(shade);
    // Under the actors: it darkens the ground and what lies there, and the lights find less to light.
    commands.add<scene::SpriteRenderer>(
        shade, scene::SpriteRenderer{.texture = art.shade,
                                     .size = Vec2{size},
                                     .tint = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F},
                                     .layer = layer::kRing,
                                     .visible = false});
    commands.add<scene::Parent>(shade, scene::Parent{owner});
    commands.add<NightShade>(shade);
}

void addWeather(scene::Scene& level, const Art& art) {
    ecs::World& world = level.world();
    world.insertResource<Forecast>();
    // Lights fall in the art's own squares, in a few dithered steps.
    world.insertResource<scene::PixelSnap>(scene::PixelSnap{.pixelsPerUnit = kTexelsPerUnit});
    scene::AmbientLight& ambient = world.resource<scene::AmbientLight>();
    ambient.pixelated = true;
    ambient.bands = 5;
    ambient.dither = true;
    world.resource<scene::PostProcess>().colorGrade.enabled = true;

    const GameState& state = world.resource<GameState>();
    addNightLight(world, state.player, balance::kLanternRadius,
                  {.r = 1.0F, .g = 0.72F, .b = 0.38F, .a = 1.0F}, 1.25F);

    const auto precipitation = [&](Weather of, f32 rate, const scene::ParticleEmitter& emitter, Vec2 from) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::Transform>(entity, scene::Transform{.position = {from, 0.0F}});
        level.add<scene::ParticleEmitter>(entity, emitter);
        level.add<Precipitation>(entity, Precipitation{.of = of, .rate = rate});
        scene::setParent(world, entity, state.camera);
    };
    precipitation(Weather::Rain, kRainPerSecond,
                  scene::ParticleEmitter{.texture = art.raindrop,
                                         .rate = 0.0F,
                                         .maxParticles = 400,
                                         .lifetime = 0.55F,
                                         .lifetimeJitter = 0.2F,
                                         .speed = 15.0F,
                                         .speedJitter = 2.0F,
                                         .direction = -1.45F,
                                         .spread = 0.02F,
                                         .spawnArea = {14.0F, 5.0F},
                                         .startSize = 0.5F,
                                         .endSize = 0.5F,
                                         .startColor = {.r = 0.6F, .g = 0.75F, .b = 1.0F, .a = 0.75F},
                                         .endColor = {.r = 0.6F, .g = 0.75F, .b = 1.0F, .a = 0.5F},
                                         .blend = scene::SpriteBlend::Alpha,
                                         .emissive = true,
                                         .layer = layer::kNumber,
                                         .startAngle = 0.12F,
                                         .snapToPixels = true},
                  {-1.0F, 4.0F});
    // Pale streaks race across: the same streak as the rain's, laid on its side.
    precipitation(Weather::Wind, kGustsPerSecond,
                  scene::ParticleEmitter{.texture = art.raindrop,
                                         .rate = 0.0F,
                                         .maxParticles = 48,
                                         .lifetime = 0.9F,
                                         .lifetimeJitter = 0.3F,
                                         .speed = 17.0F,
                                         .speedJitter = 3.0F,
                                         .direction = 0.08F,
                                         .spread = 0.02F,
                                         .spawnArea = {6.0F, 7.0F},
                                         .startSize = 1.1F,
                                         .endSize = 1.1F,
                                         .startColor = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.5F},
                                         .endColor = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F},
                                         .blend = scene::SpriteBlend::Alpha,
                                         .layer = layer::kBurst,
                                         .startAngle = -1.49F,
                                         .snapToPixels = true},
                  {-11.0F, 0.0F});
    precipitation(Weather::Wind, kLeavesPerSecond,
                  scene::ParticleEmitter{.texture = art.leaf,
                                         .rate = 0.0F,
                                         .maxParticles = 280,
                                         .lifetime = 3.0F,
                                         .lifetimeJitter = 1.0F,
                                         .speed = 0.6F,
                                         .speedJitter = 0.4F,
                                         .spawnArea = {12.0F, 8.0F},
                                         .startSize = 0.3F,
                                         .endSize = 0.26F,
                                         .startColor = {.r = 0.8F, .g = 0.55F, .b = 0.08F, .a = 1.0F},
                                         .endColor = {.r = 0.7F, .g = 0.35F, .b = 0.05F, .a = 0.4F},
                                         .blend = scene::SpriteBlend::Alpha,
                                         .layer = layer::kBurst,
                                         .startAngleJitter = 3.14F,
                                         .angularVelocityJitter = 5.0F,
                                         .swayAmplitude = 0.35F,
                                         .swayFrequency = 1.2F,
                                         .windInfluence = 1.0F,
                                         .snapToPixels = true},
                  {-8.0F, 0.0F});

    level.systems()
        .add(ecs::Phase::Update, "lantern_turn_sky", turnSky)
        .writesResource<GameState>()
        .writesResource<Forecast>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .after("lantern_spawn_waves");
    level.systems()
        .add(ecs::Phase::Update, "lantern_draw_sky", drawSky)
        .readsResource<GameState>()
        .readsResource<Art>()
        .writesResource<scene::AmbientLight>()
        .writesResource<scene::PostProcess>()
        .writesResource<scene::Wind>()
        .readsResource<scene::Time>()
        .writes<scene::ParticleEmitter>()
        .writes<scene::PointLight2D>()
        .writes<scene::SpriteRenderer>()
        .writes<NightLight>()
        .reads<NightShade>()
        .reads<Precipitation>()
        .after("lantern_turn_sky")
        .after("lantern_weather");
}

void clearWeather(ecs::World& world) {
    world.resource<Forecast>() = Forecast{};
}

} // namespace lantern
