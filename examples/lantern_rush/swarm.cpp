#include "swarm.hpp"

#include "combat.hpp"

#include <cmath>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;

/// A spark in flight.
struct Swarmling {
    Vec2 velocity{};
    /// Seconds it still flies.
    f32 life = balance::kSwarmSeconds;
};

/// When the next swarm leaves, how many sparks fly, and scratch reused every frame.
struct SwarmState {
    f32 timer = 1.0F;
    u32 flying = 0;
    std::vector<ecs::Entity> sparks;
    std::vector<ecs::Entity> near;
};

namespace {

constexpr teserra::Color kSwarmColor{.r = 1.0F, .g = 0.95F, .b = 0.55F, .a = 1.0F};

// Lets a swarm loose round the bearer when its time has come.
void launch(ecs::SystemContext& ctx, GameState& state, SwarmState& swarm, const Art& art, Vec2 center,
            u32 level, f32 dt) {
    swarm.timer -= dt;
    if (level == 0 || swarm.timer > 0.0F) {
        return;
    }
    swarm.timer = balance::swarmInterval(level);
    const u32 size = balance::swarmSize(level, state.has(Evolution::Hive));
    const f32 turn = state.random();
    ecs::Commands& commands = ctx.commands();
    for (u32 i = 0; i < size && swarm.flying < balance::kMaxSwarm; ++i) {
        const f32 angle = 6.2831853F * ((static_cast<f32>(i) / static_cast<f32>(size)) + turn);
        const Vec2 way{std::cos(angle), std::sin(angle)};
        const ecs::Entity spark = commands.create();
        commands.add<scene::Transform>(spark, scene::Transform{.position = {center + (way * 0.5F), 0.0F}});
        commands.add<scene::SpriteRenderer>(spark, scene::SpriteRenderer{.texture = art.glow,
                                                                         .size = Vec2{0.4F},
                                                                         .tint = kSwarmColor,
                                                                         .emissive = true,
                                                                         .layer = layer::kShot});
        commands.add<Swarmling>(spark, Swarmling{.velocity = way * balance::kSwarmSpeed});
        addNightLight(commands, spark, 0.9F, kSwarmColor, 0.4F);
        ++swarm.flying;
    }
}

// The nearest goblin within sight of `at`, if there is one, and where it is.
bool seek(ecs::SystemContext& ctx, SwarmState& swarm, Vec2 at, ecs::Entity& found, Vec2& where) {
    swarm.near.clear();
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), at, balance::kSwarmSight, kEnemyLayer,
                       swarm.near);
    f32 best = balance::kSwarmSight * balance::kSwarmSight;
    bool any = false;
    for (const ecs::Entity target : swarm.near) {
        const Enemy* enemy = ctx.tryGet<const Enemy>(target);
        const scene::Transform* transform = ctx.tryGet<const scene::Transform>(target);
        if (enemy == nullptr || transform == nullptr || enemy->health <= 0.0F || enemy->buried ||
            enemy->kind == EnemyKind::Decoy) {
            continue;
        }
        const Vec2 to = transform->position2D() - at;
        const f32 distance = teserra::math::dot(to, to);
        if (distance < best) {
            best = distance;
            found = target;
            where = transform->position2D();
            any = true;
        }
    }
    return any;
}

// Flies the sparks: each bends toward the nearest goblin, hurts it where it arrives and is gone; one that has
// flown its time is gone.
void fly(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    if (bearer == nullptr) {
        return;
    }
    SwarmState& swarm = ctx.resource<SwarmState>();
    const Art& art = ctx.resource<const Art>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const u32 level = state.taken(Upgrade::Swarm);
    launch(ctx, state, swarm, art, bearer->position2D(), level, dt);
    swarm.sparks.clear();
    for (const auto& [entity, spark] : ctx.view<const Swarmling>()) {
        swarm.sparks.push_back(entity);
    }
    ecs::Commands& commands = ctx.commands();
    for (const ecs::Entity entity : swarm.sparks) {
        scene::Transform* transform = ctx.tryGet<scene::Transform>(entity);
        Swarmling* spark = ctx.tryGet<Swarmling>(entity);
        if (transform == nullptr || spark == nullptr) {
            continue;
        }
        Vec2 at = transform->position2D();
        ecs::Entity goblin{};
        Vec2 where{};
        const bool seeking = seek(ctx, swarm, at, goblin, where);
        if (seeking) {
            const SwarmVelocity bent =
                homeIn({.x = spark->velocity.x, .y = spark->velocity.y}, where.x - at.x, where.y - at.y, dt);
            spark->velocity = Vec2{bent.x, bent.y};
        }
        at += spark->velocity * dt;
        transform->setPosition2D(at);
        spark->life -= dt;
        bool spent = spark->life <= 0.0F;
        if (seeking && teserra::math::length(where - at) <= balance::kSwarmReach) {
            if (Enemy* enemy = ctx.tryGet<Enemy>(goblin); enemy != nullptr && enemy->health > 0.0F) {
                damageEnemy(ctx, state, art, goblin, *enemy,
                            {.damage = balance::swarmDamage(level, state.has(Evolution::Hive)),
                             .away = where - at,
                             .number = kSwarmColor,
                             .source = Upgrade::Swarm});
                spent = true;
            }
        }
        if (spent) {
            commands.destroy(entity);
            swarm.flying = swarm.flying > 0 ? swarm.flying - 1 : 0;
        }
    }
}

} // namespace

void addSwarm(scene::Scene& level) {
    level.world().insertResource<SwarmState>();
    level.systems()
        .add(ecs::Phase::Update, "lantern_swarm", fly)
        .writesResource<GameState>()
        .writesResource<SwarmState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Swarmling>()
        .writes<Enemy>()
        .writes<Spark>()
        .after("lantern_orbit");
}

void clearSwarm(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, spark] : world.view<const Swarmling>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
    world.resource<SwarmState>() = SwarmState{};
}

} // namespace lantern

TESERRA_COMPONENT(lantern::Swarmling, "LanternSwarmling");
TESERRA_COMPONENT(lantern::SwarmState, "LanternSwarmState");
