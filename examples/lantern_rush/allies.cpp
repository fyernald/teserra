// Who fights beside the bearer: the clones a chest's EPIC item calls (#487), which shoot and pulse with the
// bearer (gameplay.cpp) and here come, keep at its sides and go; and the ghost friends of their card (#489),
// which wander near, gather gold and haunt goblins.

#include "combat.hpp"

#include <optional>
#include <vector>

namespace lantern {

/// A ghost friend (#489): where it is going, and when it chooses anew and may haunt again.
struct Ghost {
    teserra::Vec2 goal{};
    teserra::f32 chooseIn = 0.0F;
    teserra::f32 hauntIn = 0.0F;
    teserra::f32 gatherIn = 0.0F;
    teserra::f32 bob = 0.0F;
    /// Where it is without the bobbing.
    teserra::Vec2 at{};
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Ghost, "LanternGhost");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;

namespace {

/// A clone this far from the bearer is brought straight back to it.
constexpr f32 kCloneLost = 5.0F;
/// How much faster than the bearer a clone runs to its side.
constexpr f32 kCloneHurry = 1.6F;
constexpr Color kCloneTint{.r = 0.35F, .g = 0.7F, .b = 1.0F, .a = 0.75F};
constexpr Color kGhostTint{.r = 0.75F, .g = 0.95F, .b = 1.0F, .a = 0.8F};

void spawnClone(ecs::SystemContext& ctx, GameState& state, f32 side, Vec2 at) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity clone = commands.create();
    commands.add<scene::Transform>(clone, scene::Transform{.position = {at, 0.0F}});
    // Its look is the bearer's, copied from the next frame on.
    commands.add<scene::SpriteRenderer>(clone,
                                        scene::SpriteRenderer{.layer = layer::kActor, .visible = false});
    commands.add<Clone>(clone, Clone{.side = side});
    addNightLight(commands, clone, 2.0F, kCloneTint, 0.8F);
    puffAt(state, at);
}

void clones(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    const scene::SpriteRenderer* look = ctx.tryGet<const scene::SpriteRenderer>(state.player);
    const Island& island = ctx.resource<const Island>();
    const scene::Tilemap* map = ctx.tryGet<const scene::Tilemap>(island.map);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    if (bearer == nullptr || look == nullptr || walls == nullptr) {
        return;
    }
    const Vec2 center = bearer->position2D();
    const bool called = state.buffs.active(Item::Clone);
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    teserra::u32 present = 0;
    for (auto [entity, transform, sprite, clone] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const Clone>()) {
        const Vec2 at = transform.position2D();
        if (!called) {
            puffAt(state, at);
            ctx.commands().destroy(entity);
            continue;
        }
        ++present;
        const Vec2 offset = center + Vec2{clone.side * balance::kCloneSpread, 0.0F} - at;
        const f32 distance = teserra::math::length(offset);
        Vec2 next = at;
        if (distance > kCloneLost) {
            next = center;
        } else if (distance > 0.05F) {
            const f32 step = std::min(distance, state.speed * kCloneHurry * dt);
            next = walk(query, *walls, at, offset / distance * step, kBearerWidth, kFeet, true);
        }
        transform.setPosition2D(next);
        sprite = *look;
        sprite.tint = kCloneTint;
        sprite.sortDepth = -(next.y - kFeet);
    }
    if (called && present == 0) {
        spawnClone(ctx, state, -1.0F, center);
        spawnClone(ctx, state, 1.0F, center);
    }
}

void spawnGhost(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 at) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity ghost = commands.create();
    commands.add<scene::Transform>(ghost, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(ghost, scene::SpriteRenderer{.texture = art.ghost,
                                                                     .size = Vec2{0.8F},
                                                                     .tint = kGhostTint,
                                                                     .emissive = true,
                                                                     .layer = layer::kShot});
    addNightLight(commands, ghost, 2.0F, kGhostTint, 0.7F);
    commands.add<Ghost>(ghost, Ghost{.goal = at, .bob = state.random(), .at = at});
    puffAt(state, at);
}

// Where a ghost goes next: after a bag lying near the bearer, else a goblin, else anywhere about.
Vec2 nextGoal(ecs::SystemContext& ctx, GameState& state, Vec2 bearer, std::vector<ecs::Entity>& found) {
    const auto& grid = ctx.resource<const scene::CollisionState>();
    for (const teserra::u32 kind : {kSparkLayer, kEnemyLayer}) {
        found.clear();
        scene::queryRadius(grid, bearer, balance::kGhostStray, kind, found);
        if (found.empty()) {
            continue;
        }
        const auto pick = static_cast<teserra::usize>(state.random() * static_cast<f32>(found.size()));
        if (const scene::Transform* at =
                ctx.tryGet<const scene::Transform>(found[std::min(pick, found.size() - 1)])) {
            return at->position2D();
        }
    }
    const f32 angle = state.random() * 6.2831853F;
    return bearer + (Vec2{std::cos(angle), std::sin(angle)} * (1.0F + (state.random() * 3.0F)));
}

void haunt(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const teserra::u32 level = state.taken(Upgrade::Ghost);
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (level == 0 || player == nullptr) {
        return;
    }
    const Art& art = ctx.resource<const Art>();
    const Vec2 bearer = player->position2D();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const auto& grid = ctx.resource<const scene::CollisionState>();
    std::vector<ecs::Entity> found;
    teserra::u32 present = 0;
    for (auto [entity, transform, ghost] : ctx.view<scene::Transform, Ghost>()) {
        ++present;
        ghost.chooseIn -= dt;
        const Vec2 toGoal = ghost.goal - ghost.at;
        const f32 distance = teserra::math::length(toGoal);
        const bool strayed = teserra::math::length(ghost.at - bearer) > balance::kGhostStray + 1.0F;
        if (strayed) {
            ghost.goal = bearer;
        } else if (ghost.chooseIn <= 0.0F || distance < 0.2F) {
            ghost.goal = nextGoal(ctx, state, bearer, found);
            ghost.chooseIn = 0.8F + (state.random() * 1.2F);
        }
        if (distance > 0.05F) {
            const f32 speed = balance::kGhostSpeed * (strayed ? 2.0F : 1.0F);
            ghost.at += toGoal / distance * std::min(distance, speed * dt);
        }
        ghost.bob += dt;
        transform.setPosition2D(ghost.at + Vec2{0.0F, 0.15F * std::sin(ghost.bob * 3.5F)});
        // It gathers: bags near it fly to it.
        ghost.gatherIn -= dt;
        if (ghost.gatherIn <= 0.0F) {
            ghost.gatherIn = 0.15F;
            found.clear();
            scene::queryRadius(grid, ghost.at, balance::ghostReach(level), kSparkLayer, found);
            for (const ecs::Entity bag : found) {
                if (Spark* spark = ctx.tryGet<Spark>(bag); spark != nullptr && !spark->homing) {
                    spark->homing = true;
                    spark->to = entity;
                    if (state.autoplay && !state.ghostGathered) {
                        state.ghostGathered = true;
                        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: a ghost gathered gold");
                    }
                }
            }
        }
        // And haunts the nearest goblin it touches.
        ghost.hauntIn -= dt;
        if (ghost.hauntIn > 0.0F) {
            continue;
        }
        found.clear();
        scene::queryRadius(grid, ghost.at, balance::kHauntReach, kEnemyLayer, found);
        for (const ecs::Entity target : found) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            const scene::Transform* at = ctx.tryGet<const scene::Transform>(target);
            if (enemy != nullptr && at != nullptr && enemy->health > 0.0F) {
                damageEnemy(ctx, state, art, target, *enemy,
                            {.damage = balance::ghostDamage(level),
                             .away = at->position2D() - ghost.at,
                             .number = kGhostTint,
                             .source = Upgrade::Ghost});
                ghost.hauntIn = balance::kHauntSeconds;
                break;
            }
        }
    }
    for (teserra::u32 i = present; i < balance::ghosts(level); ++i) {
        spawnGhost(ctx, state, art, bearer);
    }
}

} // namespace

void addAllies(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_ghosts", haunt)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Ghost>()
        .writes<Enemy>()
        .writes<Spark>()
        .after("lantern_pulse");
    level.systems()
        .add(ecs::Phase::Update, "lantern_clones", clones)
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<scene::Time>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .reads<Clone>()
        .reads<scene::Tilemap>()
        .after("lantern_move_player");
}

void clearAllies(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, clone] : world.view<const Clone>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, ghost] : world.view<const Ghost>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
