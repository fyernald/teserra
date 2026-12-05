// The gold fallen goblins leave (#481): every one its own bag, which lies a while, trembles and is gone, or
// flies to the bearer over anything once drawn in. The times are in gold.hpp.

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::usize;
using teserra::Vec3;

namespace {

constexpr f32 kPopSeconds = 0.14F;
/// How near the bearer a drawn bag has to come.
constexpr f32 kTaken = 0.4F;

// The lying bags past the most there may be shrink away now, the oldest first.
void retire(ecs::SystemContext& ctx, std::vector<std::pair<f32, ecs::Entity>>& lying) {
    if (lying.size() <= balance::kMaxGold) {
        return;
    }
    const usize excess = lying.size() - balance::kMaxGold;
    std::nth_element(lying.begin(), lying.begin() + static_cast<std::ptrdiff_t>(excess), lying.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (usize i = 0; i < excess; ++i) {
        if (Spark* bag = ctx.tryGet<Spark>(lying[i].second)) {
            bag->left = std::min(bag->left, balance::kGoldShrinkSeconds);
        }
    }
}

void collectGold(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    const Vec2 player = bearer != nullptr ? bearer->position2D() : Vec2{};
    // Bags inside the pickup radius start flying to the bearer.
    std::vector<ecs::Entity> inReach;
    const f32 reach =
        state.pickupRadius * state.boons.reach * (state.sky.is(Weather::Night) ? balance::kNightReach : 1.0F);
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), player, reach, kSparkLayer, inReach);
    for (const ecs::Entity entity : inReach) {
        if (Spark* spark = ctx.tryGet<Spark>(entity)) {
            spark->homing = true;
        }
    }
    bool collected = false;
    state.goldClimb.tick(dt);
    // Where a bag flies: to the ghost drawing it in, or else the bearer.
    const auto drawnTo = [&](const Spark& spark) {
        const scene::Transform* ghost =
            spark.to.isNull() ? nullptr : ctx.tryGet<const scene::Transform>(spark.to);
        return ghost != nullptr ? ghost->position2D() : player;
    };
    // The bags that are not shrinking yet, with the seconds they have left.
    std::vector<std::pair<f32, ecs::Entity>> lying;
    for (auto [entity, transform, spark] : ctx.view<scene::Transform, Spark>()) {
        if (spark.popping >= 0.0F) {
            // Squashing on whoever drew it in.
            transform.setPosition2D(drawnTo(spark));
            spark.popping -= dt;
            if (spark.popping < 0.0F) {
                ctx.commands().destroy(entity);
                --state.gold;
            }
            continue;
        }
        if (!spark.homing) {
            spark.left -= dt;
            if (spark.left <= 0.0F) {
                ctx.commands().destroy(entity);
                --state.gold;
                continue;
            }
            if (spark.left > balance::kGoldShrinkSeconds) {
                lying.emplace_back(spark.left, entity);
            }
            const f32 tremble = goldTremble(spark.left);
            if (tremble > 0.0F) {
                spark.phase += tremble * dt;
                spark.phase -= std::floor(spark.phase);
                const f32 sway = std::sin(spark.phase * 2.0F * std::numbers::pi_v<f32>) * balance::kGoldSway;
                transform.setPosition2D(spark.rest + Vec2{sway, 0.0F});
                const f32 size = goldSize(spark.left);
                transform.scale = {size, size, 1.0F};
            }
            continue;
        }
        // Straight to who draws it in, over water, walls and whatever stands: nothing may keep gold from
        // them.
        const Vec2 offset = drawnTo(spark) - transform.position2D();
        const f32 distance = teserra::math::length(offset);
        if (distance < kTaken) {
            spark.popping = kPopSeconds;
            scene::Tween tween;
            static_cast<void>(tween.add(scene::TweenTrack::scale(
                Vec3{1.7F, 0.5F, 1.0F}, Vec3{0.3F, 1.6F, 1.0F}, kPopSeconds, teserra::Ease::QuadOut)));
            ctx.commands().add<scene::Tween>(entity, tween);
            ctx.commands().remove<scene::Collider>(entity);
            state.xp += spark.xp;
            collected = true;
            continue;
        }
        spark.flight += dt;
        transform.scale = Vec3{1.0F};
        transform.setPosition2D(transform.position2D() +
                                (offset / distance * std::min(distance, goldSpeed(spark.flight) * dt)));
    }
    retire(ctx, lying);
    if (collected) {
        playSound(ctx, state, ctx.resource<const Art>().pickup, 1.0F, state.goldClimb.next());
    }
    if (state.xp >= state.xpForNextLevel() && state.stressEnemies == 0) { // a stress run never pauses
        state.xp -= state.xpForNextLevel();
        ++state.level;
        deal(ctx, state, Deal::LevelUp);
    }
}

} // namespace

void dropGold(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 at, u32 xp) {
    xp = trialGold(state.trial, xp, state.goldCarry); // a night's gold is richer (#519)
    ++state.gold;
    const f32 width = xp > 1 ? 0.75F : 0.5F;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity gold = commands.create();
    commands.add<scene::Transform>(gold, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(
        gold, scene::SpriteRenderer{.texture = art.gold.texture,
                                    .uv = art.gold.uv,
                                    .size = {width, width * art.gold.size.y / art.gold.size.x},
                                    .layer = layer::kLoot});
    commands.add<scene::Collider>(gold, scene::Collider{.size = Vec2{0.4F}, .layer = kSparkLayer, .mask = 0});
    // Each trembles out of step with its neighbors.
    commands.add<Spark>(gold, Spark{.xp = xp, .rest = at, .phase = state.random()});
    addNightLight(commands, gold, xp > 1 ? 1.1F : 0.8F, {.r = 1.0F, .g = 0.78F, .b = 0.3F, .a = 1.0F}, 0.35F);
}

void addGold(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_collect_sparks", collectGold)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Spark>()
        .writes<scene::Collider>()
        .after("lantern_pulse");
}

} // namespace lantern
