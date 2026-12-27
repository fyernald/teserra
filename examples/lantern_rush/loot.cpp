// Chests and items (#464): what fallen goblins drop, the chests that appear on the island and the one a
// Goblin Chief leaves, and the buffs the items give. The odds and times are in items.hpp.

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::usize;
using teserra::Vec3;

namespace {

/// How near the bearer opens a chest or takes an item.
constexpr f32 kReach = 0.7F;
/// How far from the bearer a chest appears.
constexpr f32 kChestNear = 6.0F;
constexpr f32 kChestFar = 16.0F;
/// How far the demo's bearer goes out of its way for loot.
constexpr f32 kDemoSees = 25.0F;

void spawnPickup(ecs::SystemContext& ctx, GameState& state, const Art& art, Item item, Vec2 at) {
    ++state.pickups;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity pickup = commands.create();
    commands.add<scene::Transform>(pickup, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(pickup,
                                        scene::SpriteRenderer{.texture = art.items[static_cast<usize>(item)],
                                                              .size = Vec2{0.7F},
                                                              .layer = layer::kLoot,
                                                              .sortDepth = 1.0F});
    commands.add<scene::Collider>(pickup,
                                  scene::Collider{.size = Vec2{0.5F}, .layer = kItemLayer, .mask = 0});
    // It bobs, so it stands out from the gold.
    scene::Tween tween;
    static_cast<void>(
        tween.add(scene::TweenTrack::scale(Vec3{1.0F}, Vec3{1.2F, 1.2F, 1.0F}, 0.5F, teserra::Ease::SineInOut)
                      .repeating(scene::TweenMode::PingPong)));
    commands.add<scene::Tween>(pickup, tween);
    commands.add<Pickup>(pickup, Pickup{.item = item});
}

} // namespace

void spawnChest(ecs::SystemContext& ctx, const Art& art, Vec2 at, bool boss) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity chest = commands.create();
    commands.add<scene::Transform>(chest, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(chest,
                                        scene::SpriteRenderer{.texture = boss ? art.bossChest : art.chest,
                                                              .size = Vec2{boss ? 1.3F : 1.0F},
                                                              .material = art.shine,
                                                              .layer = layer::kActor,
                                                              .sortDepth = -(at.y - 0.3F)});
    commands.add<scene::Collider>(chest, scene::Collider{.size = Vec2{0.8F}, .layer = kItemLayer, .mask = 0});
    commands.add<Chest>(chest, Chest{.boss = boss});
    addNightLight(commands, chest, 2.5F, {.r = 1.0F, .g = 0.75F, .b = 0.25F, .a = 1.0F}, 0.9F);
}

// Words that float up.
void announce(ecs::SystemContext& ctx, GameState& state, Vec2 at, std::string_view words) {
    state.floating += ctx.resource<Pools>().full(Pooled::Number) ? 0U : 1U;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity text = ctx.resource<Pools>().take(commands, Pooled::Number);
    const Vec3 from{at + Vec2{0.0F, 0.9F}, 0.0F};
    commands.set<scene::Transform>(text, scene::Transform{.position = from});
    commands.set<scene::Text>(text, scene::Text{.text = std::string(words),
                                                .size = 0.5F,
                                                .color = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                                                .align = scene::TextAlign::Center,
                                                .pivot = {0.5F, 0.0F},
                                                .layer = layer::kNumber,
                                                .emissive = true});
    commands.set<Floating>(text, Floating{.life = 1.2F});
    scene::Tween tween;
    static_cast<void>(tween.add(
        scene::TweenTrack::position(from, from + Vec3{0.0F, 1.0F, 0.0F}, 1.2F, teserra::Ease::ExpoOut)));
    commands.set<scene::Tween>(text, tween);
}

bool leaveItem(ecs::SystemContext& ctx, GameState& state, const Art& art, Item item, Vec2 at) {
    if (state.pickups >= balance::kMaxPickups) {
        return false;
    }
    spawnPickup(ctx, state, art, item, at);
    return true;
}

namespace {

void take(ecs::SystemContext& ctx, GameState& state, const Art& art, Item item, Vec2 at) {
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush item: '{}'",
                         kItems[static_cast<usize>(item)].name);
    }
    state.buffs.take(item);
    if (item == Item::Meat) {
        state.health = std::min(state.maxHealth,
                                state.health + (state.maxHealth * balance::kMeatHeals * state.boons.healing));
    }
    announce(ctx, state, at, kItems[static_cast<usize>(item)].name);
    playSound(ctx, state, art.item);
}

// A boss chest deals cards with a better chance of the rare ones, without a level; any other offers a choice
// of items (#486).
void open(ecs::SystemContext& ctx, GameState& state, const Art& art, const Chest& chest) {
    state.shakeRequest += 0.25F;
    playSound(ctx, state, art.latch);
    playSound(ctx, state, art.chestOpen);
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush {} opened",
                         chest.boss ? "boss chest" : "chest");
    }
    deal(ctx, state, chest.boss ? Deal::BossChest : Deal::Chest);
}

// Somewhere free to walk to, a way off from the bearer.
std::optional<Vec2> chestSpot(GameState& state, const Island& island, Vec2 around) {
    for (int tries = 0; tries < 24; ++tries) {
        const f32 angle = state.random() * 6.2831853F;
        const f32 distance = kChestNear + (state.random() * (kChestFar - kChestNear));
        const Vec2 at = around + (Vec2{std::cos(angle), std::sin(angle)} * distance);
        const scene::FlowField& field = island.way->field();
        if (canStand(island, at, 0.8F, kFeet, 0.05F) && !field.empty() &&
            field.cost(field.grid().cellAt(footing(at, kFeet))) != scene::FlowField::kUnreachable) {
            return at;
        }
    }
    return std::nullopt;
}

// Runs the buffs, sends chests, opens and takes what the bearer walks into and pulls the gold.
void loot(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    state.buffs.tick(ctx.resource<const scene::Time>().deltaSeconds());
    const Art& art = ctx.resource<const Art>();
    const Island& island = ctx.resource<const Island>();
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    const Vec2 center = bearer != nullptr ? bearer->position2D() : Vec2{};
    if (const std::optional<Item> chosen = std::exchange(state.chosenItem, std::nullopt)) {
        take(ctx, state, art, *chosen, center);
    }

    u32 chests = 0;
    std::optional<Vec2> nearest;
    f32 best = kDemoSees * kDemoSees;
    const auto consider = [&](Vec2 at) {
        const Vec2 offset = at - center;
        if (const f32 distance = teserra::math::dot(offset, offset); distance < best) {
            best = distance;
            nearest = at;
        }
    };
    for (const auto& [entity, transform, chest] : ctx.view<const scene::Transform, const Chest>()) {
        chests += chest.boss ? 0U : 1U;
        consider(transform.position2D());
    }
    for (const auto& [entity, transform, pickup] : ctx.view<const scene::Transform, const Pickup>()) {
        consider(transform.position2D());
    }
    // The demo also goes to a mine that is ready, to show its blessing.
    if (state.autoplay && state.shrineAt) {
        consider(*state.shrineAt);
    }
    state.lootAt = nearest;
    if (state.stressEnemies == 0 && state.seconds >= state.nextChestSeconds && chests < balance::kMaxChests) {
        if (const std::optional<Vec2> at = chestSpot(state, island, center)) {
            spawnChest(ctx, art, *at, false);
            state.nextChestSeconds = state.seconds + (state.autoplay ? balance::kDemoChestEverySeconds
                                                                     : balance::kChestEverySeconds);
        }
    }

    std::vector<ecs::Entity> touched;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), center, kReach, kItemLayer, touched);
    for (const ecs::Entity entity : touched) {
        if (const Pickup* pickup = ctx.tryGet<const Pickup>(entity)) {
            take(ctx, state, art, pickup->item, center);
            --state.pickups;
            ctx.commands().destroy(entity);
        } else if (const Chest* chest = ctx.tryGet<const Chest>(entity)) {
            open(ctx, state, art, *chest);
            ctx.commands().destroy(entity);
            if (state.phase != RoundPhase::Playing) {
                break; // its cards are up
            }
        }
    }

    if (state.buffs.active(Item::Magnet)) {
        for (auto [entity, spark] : ctx.view<Spark>()) {
            spark.homing = true;
        }
    }
}

} // namespace

void dropLoot(ecs::SystemContext& ctx, GameState& state, const Art& art, EnemyKind kind, Vec2 at) {
    if (kind == EnemyKind::Lord) {
        spawnChest(ctx, art, at, true);
        return;
    }
    if (state.stressEnemies == 0 && state.pickups < balance::kMaxPickups &&
        state.random() < balance::kDropChance) {
        spawnPickup(ctx, state, art, pickItem(state.random(), &ItemSpec::dropWeight), at);
    }
}

void addLoot(scene::Scene& level) {
    using ecs::Phase;
    level.systems()
        .add(Phase::Update, "lantern_loot", loot)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .reads<Chest>()
        .reads<Pickup>()
        .writes<Spark>()
        .after("lantern_collect_sparks");
}

void clearLoot(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, chest] : world.view<const Chest>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, pickup] : world.view<const Pickup>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
