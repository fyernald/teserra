// The tension of a Goblin Chief's fight (#512): a heartbeat that quickens as the chief weakens, music a
// little faster, and the ground shaking under the chief's steps. It comes with the chief and goes with it.
// The rules are in tension.hpp; the vignette's red pulse is in post.cpp.

#include "tension.hpp"

#include "chief.hpp"
#include "combat.hpp"

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::f32;
using teserra::Vec2;

namespace {

void tension(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    // A menu, a card screen or a chief's entrance holds all of it as it is.
    const bool still = state.phase == RoundPhase::Paused || state.phase == RoundPhase::LevelUp ||
                       state.phase == RoundPhase::Entrance;
    if (still) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Enemy* chief = ctx.tryGet<const Enemy>(state.lord);
    const scene::Transform* where = ctx.tryGet<const scene::Transform>(state.lord);
    const bool lives = state.phase == RoundPhase::Playing && chief != nullptr && where != nullptr &&
                       chief->kind == EnemyKind::Lord && chief->health > 0.0F;
    state.tension = tensionStep(state.tension, lives, dt);
    for (auto [entity, source, track] : ctx.view<scene::AudioSource, const MusicTrack>()) {
        source.pitch = musicPitch(state.tension);
    }
    state.sinceHeart += dt;
    if (!lives) {
        state.heartIn = 0.0F;
        state.chiefStepIn = 0.0F;
        return;
    }
    const f32 share = chief->health / chief->maxHealth;
    state.heartIn -= dt;
    if (state.heartIn <= 0.0F) {
        state.heartIn = heartbeatSeconds(share);
        state.sinceHeart = 0.0F;
        playSound(ctx, state, ctx.resource<const Art>().heartbeat, 0.5F + (0.5F * state.tension));
    }
    // Its steps raise dust and shake the ground a little while it walks.
    if (!chief->held) {
        state.chiefStepIn -= dt;
        if (state.chiefStepIn <= 0.0F) {
            state.chiefStepIn = balance::kChiefStepSeconds;
            puffAt(state, footing(where->position2D(), kFeet * balance::kChiefScale));
            state.shakeRequest += balance::kChiefStepShake;
        }
    }
}

} // namespace

void addTension(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_tension", tension)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .reads<Enemy>()
        .reads<scene::Transform>()
        .writes<scene::AudioSource>()
        .reads<MusicTrack>()
        .after("lantern_chiefs")
        .before("lantern_feel");
}

} // namespace lantern
