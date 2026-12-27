#include "spit.hpp"

#include "combat.hpp"

#include <algorithm>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;

namespace {

constexpr teserra::Color kSpitColor{.r = 0.35F, .g = 1.0F, .b = 0.2F, .a = 1.0F};

// Makes the spitters spit at the bearer: those that have stopped, or are about to, and whose time has come.
void spitAtBearer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    if (bearer == nullptr) {
        return;
    }
    const Vec2 target = bearer->position2D();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Art& art = ctx.resource<const Art>();
    ecs::Commands& commands = ctx.commands();
    for (auto [entity, transform, enemy] : ctx.view<const scene::Transform, Enemy>()) {
        // A frozen spitter, one in a move of its own and one under the ground do not spit.
        if (enemy.kind != EnemyKind::Spitter || enemy.pace == 0.0F || enemy.held || enemy.buried) {
            continue;
        }
        enemy.spitIn = std::max(0.0F, enemy.spitIn - (dt * enemy.pace));
        if (enemy.spitIn > 0.0F) {
            continue;
        }
        const Vec2 at = transform.position2D();
        const Vec2 toBearer = target - at;
        const f32 distance = teserra::math::length(toBearer);
        if (!spitterMaySpit(distance) || ctx.resource<Pools>().full(Pooled::Blob) || distance < 0.01F) {
            continue; // it waits, ready, until the bearer is in range
        }
        enemy.spitIn = spitDelay(state.random());
        ++state.spits;
        const Vec2 way = toBearer / distance;
        const ecs::Entity blob = ctx.resource<Pools>().take(commands, Pooled::Blob);
        commands.set<scene::Transform>(blob, scene::Transform{.position = {at + (way * 0.4F), 0.0F}});
        commands.set<scene::SpriteRenderer>(blob, scene::SpriteRenderer{.texture = art.glow,
                                                                        .size = Vec2{0.55F},
                                                                        .tint = kSpitColor,
                                                                        .emissive = true,
                                                                        .layer = layer::kShot});
        commands.set<Spit>(blob, Spit{.vx = way.x * balance::kSpitSpeed, .vy = way.y * balance::kSpitSpeed});
        addNightLight(commands, blob, 1.0F, kSpitColor, 0.5F);
    }
}

// Flies the blobs: one that reaches the bearer hurts it and is gone, one that has flown its time is gone.
void flySpits(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    const Vec2 target = bearer != nullptr ? bearer->position2D() : Vec2{};
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    ecs::Commands& commands = ctx.commands();
    for (auto [entity, transform, spit] : ctx.view<scene::Transform, Spit>()) {
        const Vec2 at = transform.position2D() + (Vec2{spit.vx, spit.vy} * dt);
        transform.setPosition2D(at);
        spit.life -= dt;
        // A dash goes through them, and so does the moment of safety after a hurt.
        const bool vulnerable = state.dash.safe <= 0.0F && state.hurtCooldown <= 0.0F;
        // An orb of the Orbit card stops it (#441).
        bool stopped = false;
        for (u32 i = 0; i < state.orbCount; ++i) {
            stopped = stopped || orbBlocks(teserra::math::length(state.orbs[i] - at));
        }
        const bool hit =
            !stopped && vulnerable && bearer != nullptr && spitHits(teserra::math::length(target - at));
        if (hit) {
            hurtBearer(ctx, state, spit.damage);
        }
        if (hit || stopped || spit.life <= 0.0F) {
            ctx.resource<Pools>().give(commands, Pooled::Blob, entity);
            state.spits = state.spits > 0 ? state.spits - 1 : 0;
        }
    }
}

} // namespace

void addSpitters(scene::Scene& level) {
    auto& systems = level.systems();
    systems.add(ecs::Phase::Update, "lantern_spit", spitAtBearer)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .reads<scene::Transform>()
        .writes<Enemy>()
        .after("lantern_chase");
    systems.add(ecs::Phase::Update, "lantern_fly_spits", flySpits)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Spit>()
        .after("lantern_spit");
}

void clearSpits(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, spit] : world.view<const Spit>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.resource<Pools>().discard(world, entity);
    }
}

} // namespace lantern
