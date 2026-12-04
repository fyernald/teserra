// The post-processing the game drives over the engine's chain (#435): the bloom and vignette of an EPIC
// card's arrival (#491), the vignettes of a chief's slam and rage (#492) and the pulse of a frenzy (#500).
// The weather owns the color grade (weather.cpp).

#include "combat.hpp"
#include "reveal.hpp"

#include <algorithm>
#include <cmath>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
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
    // The scene target is not HDR, so nothing exceeds 1: the brightest bloom from below it.
    const f32 glow = std::max(0.9F * arrival, 0.35F * frenzy);
    post.bloom = {.enabled = glow > 0.0F, .threshold = 0.55F, .knee = 0.25F, .intensity = glow};
    // One vignette: whatever is strongest now colors it.
    const f32 slam =
        inPlay && state.sinceSlam >= 0.0F ? std::max(0.0F, 1.0F - (state.sinceSlam / kSlamSeconds)) : 0.0F;
    const f32 rage = inPlay && state.chiefRaging ? 0.34F + (0.08F * std::sin(state.seconds * 5.0F)) : 0.0F;
    f32 strength = 0.65F * arrival;
    Color color{.r = 0.16F, .g = 0.05F, .b = 0.0F, .a = 1.0F};
    if (rage > strength) {
        strength = rage;
        color = {.r = 0.35F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    }
    if (0.4F * frenzy > strength) {
        strength = 0.4F * frenzy;
        color = {.r = 0.45F, .g = 0.22F, .b = 0.0F, .a = 1.0F};
    }
    if (0.6F * slam > strength) {
        strength = 0.6F * slam;
        color = {.r = 0.05F, .g = 0.02F, .b = 0.0F, .a = 1.0F};
    }
    post.vignette = {
        .enabled = strength > 0.0F, .intensity = strength, .radius = 0.3F, .softness = 0.7F, .color = color};
}

} // namespace

void addPost(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_post", drivePost)
        .readsResource<GameState>()
        .writesResource<scene::PostProcess>()
        .after("lantern_feel");
}

} // namespace lantern
