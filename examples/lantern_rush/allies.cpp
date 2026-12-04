// Who fights beside the bearer: the clones a chest's EPIC item calls (#487). They shoot and pulse with the
// bearer (gameplay.cpp); here they come, keep at its sides and go.

#include "combat.hpp"

#include <optional>
#include <vector>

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
            next = walk(query, *walls, at, offset / distance * step, kBearerWidth, kFeet);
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

} // namespace

void addAllies(scene::Scene& level) {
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
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
