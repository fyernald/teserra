#include "orbit.hpp"

#include "combat.hpp"

#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;

/// One of the orbs that circle the bearer; shown while the card has that many.
struct Orb {
    u32 index = 0;
};

/// When the orbs next hurt what they touch, and scratch for the goblins near one.
struct OrbitState {
    f32 tick = 0.0F;
    std::vector<ecs::Entity> near;
};

namespace {

constexpr teserra::Color kOrbColor{.r = 0.55F, .g = 0.85F, .b = 1.0F, .a = 1.0F};

// Moves the orbs round the bearer, tells the game where they are (the spitters' blobs are stopped by them)
// and, every tick, hurts the goblins they touch.
void circle(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    if (bearer == nullptr) {
        return;
    }
    const Vec2 center = bearer->position2D();
    const u32 level = state.taken(Upgrade::Orbit);
    const bool ring = state.has(Evolution::Ring);
    const u32 count = balance::orbCount(level, ring);
    const f32 scale = ring ? balance::kRingScale : 1.0F;
    const f32 turns = state.seconds * balance::kOrbitTurnsPerSecond;
    state.orbCount = count;
    for (auto [entity, transform, sprite, orb] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const Orb>()) {
        const bool shown = orb.index < count;
        sprite.visible = shown;
        if (!shown) {
            continue;
        }
        const OrbStep step = orbStep(orb.index, count, turns);
        const Vec2 at = center + Vec2{step.x, step.y};
        sprite.size = Vec2{0.8F * scale};
        transform.setPosition2D(at);
        state.orbs[orb.index] = at;
    }
    OrbitState& orbit = ctx.resource<OrbitState>();
    orbit.tick -= ctx.resource<const scene::Time>().deltaSeconds();
    if (count == 0 || orbit.tick > 0.0F) {
        return;
    }
    orbit.tick = balance::kOrbTick;
    const Art& art = ctx.resource<const Art>();
    for (u32 i = 0; i < count; ++i) {
        const Vec2 at = state.orbs[i];
        orbit.near.clear();
        scene::queryRadius(ctx.resource<const scene::CollisionState>(), at, balance::kOrbReach * scale,
                           kEnemyLayer, orbit.near);
        for (const ecs::Entity target : orbit.near) {
            const scene::Transform* where = ctx.tryGet<const scene::Transform>(target);
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            if (enemy == nullptr || where == nullptr || enemy->health <= 0.0F) {
                continue;
            }
            damageEnemy(ctx, state, art, target, *enemy,
                        {.damage = balance::orbDamage(level, ring),
                         .away = where->position2D() - at,
                         .number = kOrbColor,
                         .source = Upgrade::Orbit});
        }
    }
}

} // namespace

void addOrbit(scene::Scene& level, const Art& art) {
    ecs::World& world = level.world();
    world.insertResource<OrbitState>();
    for (u32 i = 0; i < balance::kMaxOrbs; ++i) {
        const ecs::Entity orb = level.spawn();
        level.add<scene::Transform>(orb);
        level.add<scene::SpriteRenderer>(orb, scene::SpriteRenderer{.texture = art.glow,
                                                                    .size = Vec2{0.8F},
                                                                    .tint = kOrbColor,
                                                                    .emissive = true,
                                                                    .layer = layer::kShot,
                                                                    .visible = false});
        level.add<Orb>(orb, Orb{.index = i});
    }
    level.systems()
        .add(ecs::Phase::Update, "lantern_orbit", circle)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .writesResource<OrbitState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<Enemy>()
        .writes<Spark>()
        .reads<Orb>()
        .after("lantern_chase");
}

void clearOrbit(ecs::World& world) {
    for (auto [entity, sprite, orb] : world.view<scene::SpriteRenderer, const Orb>()) {
        sprite.visible = false;
    }
    world.resource<OrbitState>() = OrbitState{};
}

} // namespace lantern

TESERRA_COMPONENT(lantern::Orb, "LanternOrb");
TESERRA_COMPONENT(lantern::OrbitState, "LanternOrbitState");
