// The relics (#499): three are dealt as a round starts, and the one taken changes the round. The numbers are
// in relics.hpp.

#include "relics.hpp"

#include "combat.hpp"

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::f32;
using teserra::Vec2;

namespace {

void relics(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.stressEnemies > 0) {
        return;
    }
    if (state.relicDue) {
        state.relicDue = false;
        deal(ctx, state, Deal::Relic);
        return;
    }
    if (!state.relicChest) {
        return;
    }
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (player != nullptr) {
        // A few steps to a side, where it is seen; or underfoot, if there is no ground there.
        const Island& island = ctx.resource<const Island>();
        Vec2 at = player->position2D();
        for (const f32 aside : {3.0F, -3.0F}) {
            const Vec2 there = player->position2D() + Vec2{aside, 0.0F};
            if (canStand(island, there, 0.8F, kFeet, 0.05F)) {
                at = there;
                break;
            }
        }
        spawnChest(ctx, ctx.resource<const Art>(), at, false);
        state.relicChest = false;
    }
}

} // namespace

void takeRelic(ecs::World& world, GameState& state, Relic relic) {
    const RelicSpec& spec = kRelics[static_cast<teserra::usize>(relic)];
    state.relic = relic;
    state.boons = spec.effects;
    state.maxHealth *= state.boons.health;
    state.health = state.maxHealth;
    state.relicChest = state.boons.chest;
    if (state.boons.burningSteps) {
        applyUpgrade(world, state, Upgrade::BurnTrail);
    }
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: the demo takes the relic '{}'", spec.name);
    }
}

void addRelics(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_relics", relics)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<Island>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .after("lantern_collect_sparks");
}

} // namespace lantern
