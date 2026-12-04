// The post-processing the game drives over the engine's chain (#435): the bloom and vignette of an EPIC
// card's arrival (#491). The weather owns the color grade (weather.cpp).

#include "combat.hpp"
#include "reveal.hpp"

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;

namespace {

// Written every frame, so that nothing outlasts what lit it.
void drivePost(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    scene::PostProcess& post = ctx.resource<scene::PostProcess>();
    const teserra::f32 arrival = arrivalPulse(state.sinceArrival);
    // The scene target is not HDR, so nothing exceeds 1: the brightest bloom from below it.
    post.bloom = {.enabled = arrival > 0.0F, .threshold = 0.55F, .knee = 0.25F, .intensity = 0.9F * arrival};
    post.vignette = {.enabled = arrival > 0.0F,
                     .intensity = 0.65F * arrival,
                     .radius = 0.3F,
                     .softness = 0.7F,
                     .color = {.r = 0.16F, .g = 0.05F, .b = 0.0F, .a = 1.0F}};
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
