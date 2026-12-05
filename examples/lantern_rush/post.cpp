// The post-processing the game drives over the engine's chain (#435): a soft bloom and calm corners at all
// times (#520), the blaze of an EPIC card's arrival (#491), the vignettes of a chief's slam and rage (#492)
// and the pulse of a frenzy (#500); and the lens effects (lens.hpp): a hit parts the colors, blasts push
// rings through the picture and the air shimmers over fire. The weather owns the color grade (weather.cpp).
// Only values are written each frame: which effects run stays the debug UI's to switch.

#include "post.hpp"

#include "combat.hpp"
#include "lens.hpp"
#include "reveal.hpp"
#include "tension.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::f32;
using teserra::Vec2;

namespace {

/// How long the dark of a slam takes to lift.
constexpr f32 kSlamSeconds = 0.4F;
/// How many fires in view the shimmer picks from: all the trail's patches and as many of a chief's fires.
constexpr std::size_t kMaxFires = std::size_t{2} * balance::kMaxPatches;

// The shimmer over the fires in view.
void shimmer(ecs::SystemContext& ctx, scene::Distortion& distortion, Vec2 camera, Vec2 half, f32 grow) {
    std::array<Heat, kMaxFires> fires{};
    std::size_t count = 0;
    for (const auto& [entity, transform, source] : ctx.view<const scene::Transform, const HeatSource>()) {
        // Heat rises: the air above the flames is what moves.
        const Vec2 at = transform.position2D() + Vec2{0.0F, source.reach * 0.4F};
        if (count < fires.size() && !outOfView(at, camera, half, source.reach)) {
            fires[count++] = {.at = at, .reach = source.reach, .push = source.push};
        }
    }
    Hazes picked{};
    const teserra::u32 hazes = pickHeat({fires.data(), count}, camera, picked);
    for (teserra::u32 i = 0; i < hazes; ++i) {
        distortion.hazes[i] = {.center = pictureUv(picked[i].at, camera, half),
                               .radius = picked[i].reach / kViewHeight,
                               .strength = picked[i].push * grow};
    }
}

// What bends and splits the picture. `hurt` is how strongly a hit still shows.
void drive(ecs::SystemContext& ctx, const GameState& state, scene::PostProcess& post, f32 hurt) {
    const teserra::UVec2 output = ctx.resource<const scene::UiScreen>().outputSize;
    const f32 grow = static_cast<f32>(output.y) / balance::kLensHeight;
    post.pixelStep = artPixelStep(output.y, kTexelsPerUnit);
    post.aberration.offset = balance::kHurtSplit * hurt * grow;
    post.distortion.time = state.seconds;
    post.distortion.shockwaves = {};
    post.distortion.hazes = {};
    scene::Shockwave arrival = arrivalRing(state.sinceArrival);
    if (arrival.strength > 0.0F) {
        arrival.strength *= grow;
        post.distortion.shockwaves[0] = arrival;
    }
    const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
    if (state.phase != RoundPhase::Playing || camera == nullptr) {
        return;
    }
    const Vec2 at = camera->position2D();
    const Vec2 half = viewHalf(output.x, output.y);
    for (std::size_t i = 0; i < state.ripples.size(); ++i) {
        const Ripple& ripple = state.ripples[i];
        post.distortion.shockwaves[i] = {.center = pictureUv(ripple.at, at, half),
                                         .radius = rippleReach(ripple) / kViewHeight,
                                         .strength = ripplePush(ripple) * grow};
    }
    shimmer(ctx, post.distortion, at, half, grow);
}

// Written every frame, so that nothing outlasts what lit it.
void drivePost(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    scene::PostProcess& post = ctx.resource<scene::PostProcess>();
    const f32 arrival = arrivalPulse(state.sinceArrival);
    const bool inPlay = state.phase == RoundPhase::Playing || state.phase == RoundPhase::Paused ||
                        state.phase == RoundPhase::Entrance;
    // A frenzy (#500) pulses, its end fading out.
    const f32 frenzy =
        inPlay && state.streak.frenzied()
            ? std::min(1.0F, state.streak.frenzy) * (0.75F + (0.25F * std::sin(state.seconds * 9.0F)))
            : 0.0F;
    // The scene target is not HDR, so nothing exceeds 1: what glows is what comes close to it.
    const Glow glow = glowOf(arrival, frenzy);
    post.bloom.threshold = glow.threshold;
    post.bloom.knee = 0.08F;
    post.bloom.intensity = glow.intensity;
    const f32 slam =
        inPlay && state.sinceSlam >= 0.0F ? std::max(0.0F, 1.0F - (state.sinceSlam / kSlamSeconds)) : 0.0F;
    const f32 rage = inPlay && state.chiefRaging ? 0.34F + (0.08F * std::sin(state.seconds * 5.0F)) : 0.0F;
    const f32 wound = inPlay && state.maxHealth > 0.0F ? woundOf(state.health / state.maxHealth) : 0.0F;
    // A hit (#436): the corners flash red as the colors part.
    const f32 hurt = state.phase == RoundPhase::Playing && state.hurtCooldown > 0.0F
                         ? hurtPulse(balance::kHurtCooldown - state.hurtCooldown)
                         : 0.0F;
    drive(ctx, state, post, hurt);
    const Shade shade = vignetteOf(
        {woundShade(wound),
         {balance::kHurtVignette * hurt, {.r = 0.5F, .g = 0.0F, .b = 0.02F, .a = 1.0F}},
         {0.65F * arrival, {.r = 0.16F, .g = 0.05F, .b = 0.0F, .a = 1.0F}},
         {rage, {.r = 0.35F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
         {0.4F * frenzy, {.r = 0.45F, .g = 0.22F, .b = 0.0F, .a = 1.0F}},
         {0.6F * slam, {.r = 0.05F, .g = 0.02F, .b = 0.0F, .a = 1.0F}},
         // The pulse of a chief's fight (#512): one flash to a heartbeat.
         {tensionVignette(state.tension, state.sinceHeart), {.r = 0.4F, .g = 0.0F, .b = 0.0F, .a = 1.0F}}});
    post.vignette.intensity = shade.strength;
    const f32 start = vignetteStart(std::max(wound, balance::kHurtClose * hurt));
    post.vignette.radius = start;
    post.vignette.softness = 1.0F - start;
    post.vignette.color = shade.color;
}

} // namespace

void addPost(scene::Scene& level) {
    scene::PostProcess& post = level.world().resource<scene::PostProcess>();
    post.bloom.enabled = true;
    post.vignette.enabled = true;
    post.aberration.enabled = true;
    post.distortion.enabled = true;
    level.systems()
        .add(ecs::Phase::Update, "lantern_post", drivePost)
        .readsResource<GameState>()
        .readsResource<scene::UiScreen>()
        .writesResource<scene::PostProcess>()
        .reads<scene::Transform>()
        .reads<HeatSource>()
        .after("lantern_feel");
}

} // namespace lantern
