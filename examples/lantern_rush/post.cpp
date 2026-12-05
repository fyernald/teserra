// The post-processing the game drives over the engine's chain (#435): a soft bloom and calm corners at all
// times (#520), the blaze of an EPIC card's arrival (#491), the vignettes of a chief's slam and rage (#492)
// and the pulse of a frenzy (#500). The weather owns the color grade (weather.cpp). Only values are written
// each frame: which effects run stays the debug UI's to switch.

#include "post.hpp"

#include "combat.hpp"
#include "reveal.hpp"

#include <algorithm>
#include <cmath>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::f32;

namespace {

/// How long the dark of a slam takes to lift.
constexpr f32 kSlamSeconds = 0.4F;

// Written every frame, so that nothing outlasts what lit it.
void drivePost(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    scene::PostProcess& post = ctx.resource<scene::PostProcess>();
    const f32 arrival = arrivalPulse(state.sinceArrival);
    const bool inPlay = state.phase == RoundPhase::Playing || state.phase == RoundPhase::Paused;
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
    const Shade shade = vignetteOf({woundShade(wound),
                                    {0.65F * arrival, {.r = 0.16F, .g = 0.05F, .b = 0.0F, .a = 1.0F}},
                                    {rage, {.r = 0.35F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
                                    {0.4F * frenzy, {.r = 0.45F, .g = 0.22F, .b = 0.0F, .a = 1.0F}},
                                    {0.6F * slam, {.r = 0.05F, .g = 0.02F, .b = 0.0F, .a = 1.0F}}});
    post.vignette.intensity = shade.strength;
    const f32 start = vignetteStart(wound);
    post.vignette.radius = start;
    post.vignette.softness = 1.0F - start;
    post.vignette.color = shade.color;
}

} // namespace

void addPost(scene::Scene& level) {
    scene::PostProcess& post = level.world().resource<scene::PostProcess>();
    post.bloom.enabled = true;
    post.vignette.enabled = true;
    level.systems()
        .add(ecs::Phase::Update, "lantern_post", drivePost)
        .readsResource<GameState>()
        .writesResource<scene::PostProcess>()
        .after("lantern_feel");
}

} // namespace lantern
