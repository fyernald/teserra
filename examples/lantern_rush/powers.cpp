// The arrows' elements (#461) and the cards that act on their own (#462): statuses on goblins, lightning that
// jumps on and falls from above, the aura and leeching. Their numbers are in balance.hpp and the statuses'
// rules in status.hpp.

#include "combat.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::u8;
using teserra::usize;
using teserra::Vec3;

/// A piece of a lightning bolt, gone in a moment.
struct Zap {
    f32 left = 0.12F;
};

/// A patch of the burning trail (#490).
struct FirePatch {
    f32 left = 0.0F;
};

/// The aura's circle around the bearer.
struct AuraCircle {};

/// The ring that shows the shield (#518), while it holds.
struct ShieldRing {};

/// One of the emitters that spark on goblins with a status (`element`), or where lightning strikes.
struct Sparks {
    u32 element = 0;
    u32 index = 0;
};

enum class SparkElement : u8 {
    Venom,
    Frost,
    Blaze,
    Storm,
    Count
};
inline constexpr usize kSparkElements = static_cast<usize>(SparkElement::Count);

/// What the systems here keep between frames (a world resource).
struct Powers {
    /// Where goblins with each status are this frame, and where lightning struck.
    std::array<std::vector<Vec2>, kSparkElements> spots;
    f32 sparkTimer = 0.0F;
    u32 sparkRound = 0;
    u32 zaps = 0;
    /// The burning trail: its patches, where the last one fell and when they next light what stands on them.
    u32 patches = 0;
    Vec2 patchAt{};
    f32 trailTimer = 0.0F;
    f32 strikeTimer = 1.0F;
    f32 auraTimer = 0.0F;
    // Scratch, reused every frame.
    std::vector<ecs::Entity> near;
    std::vector<std::pair<ecs::Entity, Burning>> ignitions;
    std::vector<ArrowHits::Hit> hits;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Zap, "LanternZap");
TESERRA_COMPONENT(lantern::AuraCircle, "LanternAuraCircle");
TESERRA_COMPONENT(lantern::ShieldRing, "LanternShieldRing");
TESERRA_COMPONENT(lantern::FirePatch, "LanternFirePatch");
TESERRA_COMPONENT(lantern::Sparks, "LanternSparks");
TESERRA_COMPONENT(lantern::Powers, "LanternPowers");

namespace lantern {
namespace {

constexpr u32 kMaxZaps = 160;
/// Lightning that jumps starts from at most this many hits a frame.
constexpr u32 kMaxChains = 12;
constexpr u32 kSparkEmitters = 8;
constexpr f32 kSparkEvery = 0.08F;
constexpr f32 kZapPiece = 0.5F;
constexpr f32 kStrikeHeight = 4.0F;

// The colors statuses wash over a goblin.
const Color kNoWash{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
const Color kVenomWash{.r = 0.2F, .g = 0.85F, .b = 0.1F, .a = 0.45F};
const Color kBlazeWash{.r = 1.0F, .g = 0.4F, .b = 0.02F, .a = 0.4F};
const Color kChillWash{.r = 0.3F, .g = 0.65F, .b = 1.0F, .a = 0.45F};
const Color kFrozenWash{.r = 0.6F, .g = 0.85F, .b = 1.0F, .a = 0.75F};

Vec2 positionOf(ecs::SystemContext& ctx, ecs::Entity entity) {
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(entity);
    return transform != nullptr ? transform->position2D() : Vec2{};
}

// A jagged bolt from `from` to `to`, in pieces of one size so its pixels stay square.
void spawnZap(ecs::SystemContext& ctx, Powers& powers, const Art& art, Vec2 from, Vec2 to) {
    const Vec2 along = to - from;
    const f32 length = teserra::math::length(along);
    if (length < 0.05F) {
        return;
    }
    const auto pieces = static_cast<u32>(std::ceil(length / kZapPiece));
    const f32 angle = std::atan2(along.y, along.x);
    ecs::Commands& commands = ctx.commands();
    for (u32 i = 0; i < pieces && powers.zaps < kMaxZaps; ++i) {
        ++powers.zaps;
        const Vec2 at = from + (along * ((static_cast<f32>(i) + 0.5F) / static_cast<f32>(pieces)));
        const ecs::Entity piece = commands.create();
        scene::Transform transform{.position = {at, 0.0F}};
        transform.setRotation2D(angle);
        commands.add<scene::Transform>(piece, transform);
        commands.add<scene::SpriteRenderer>(
            piece, scene::SpriteRenderer{.texture = art.zap[i % art.zap.size()],
                                         .size = Vec2{length / static_cast<f32>(pieces), kZapPiece},
                                         .emissive = true,
                                         .layer = layer::kBurst});
        commands.add<Zap>(piece);
    }
    powers.spots[static_cast<usize>(SparkElement::Storm)].push_back(to);
}

// The nearest goblin to `from` within `range` that is not in `except`.
ecs::Entity nearestOther(ecs::SystemContext& ctx, Powers& powers, Vec2 from, f32 range,
                         const std::array<ecs::Entity, kMaxJumps + 1>& except) {
    powers.near.clear();
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), from, range, kEnemyLayer, powers.near);
    ecs::Entity nearest{};
    f32 best = range * range * 2.0F;
    for (const ecs::Entity other : powers.near) {
        const Enemy* enemy = ctx.tryGet<Enemy>(other);
        if (enemy == nullptr || enemy->health <= 0.0F || std::ranges::find(except, other) != except.end()) {
            continue;
        }
        const Vec2 offset = positionOf(ctx, other) - from;
        const f32 distance = teserra::math::dot(offset, offset);
        if (distance < best) {
            best = distance;
            nearest = other;
        }
    }
    return nearest;
}

// Storm arrows: from the goblin an arrow hit, lightning jumps from one to the next.
void jump(ecs::SystemContext& ctx, GameState& state, Powers& powers, const Art& art,
          const ArrowHits::Hit& hit) {
    const u32 level = state.taken(Upgrade::Storm);
    std::array<ecs::Entity, kMaxJumps + 1> seen{};
    seen[0] = hit.enemy;
    Vec2 from = positionOf(ctx, hit.enemy);
    const f32 damage = hit.damage * balance::jumpShare(level) *
                       (state.sky.is(Weather::Rain) ? balance::kRainLightning : 1.0F);
    for (u32 i = 0; i < balance::jumps(level); ++i) {
        const ecs::Entity next = nearestOther(ctx, powers, from, balance::kJumpRange, seen);
        Enemy* enemy = next == ecs::Entity{} ? nullptr : ctx.tryGet<Enemy>(next);
        if (enemy == nullptr) {
            return;
        }
        seen[i + 1] = next;
        const Vec2 at = positionOf(ctx, next);
        spawnZap(ctx, powers, art, from, at);
        damageEnemy(ctx, state, art, next, *enemy,
                    {.damage = damage, .away = at - from, .number = kStormColor, .source = Upgrade::Storm});
        from = at;
    }
}

// Puts a status on a goblin: changes the one it has, or gives it one.
template <typename Status, typename Change>
void afflict(ecs::SystemContext& ctx, ecs::Entity enemy, Change&& change) {
    if (Status* status = ctx.tryGet<Status>(enemy)) {
        if (!over(*status)) { // one that is over is on its way out already
            change(*status);
        }
        return;
    }
    Status status;
    change(status);
    ctx.commands().add<Status>(enemy, status);
}

// What this frame's arrows leave behind. Each goblin once per element, however many arrows hit it, as a
// status that is not there yet cannot be added twice; poison counts every one.
void applyElements(ecs::SystemContext& ctx, GameState& state, Powers& powers, const Art& art) {
    ArrowHits& arrows = ctx.resource<ArrowHits>();
    powers.hits.swap(arrows.struck);
    arrows.struck.clear();
    const u32 venom = state.taken(Upgrade::Venom);
    const u32 frost = state.taken(Upgrade::Frost);
    const u32 blaze = state.taken(Upgrade::Blaze);
    u32 chains = 0;
    for (usize i = 0; i < powers.hits.size(); ++i) {
        const ArrowHits::Hit& hit = powers.hits[i];
        const Enemy* enemy = ctx.tryGet<const Enemy>(hit.enemy);
        if (enemy == nullptr || enemy->health <= 0.0F) {
            continue;
        }
        if (state.taken(Upgrade::Storm) > 0 && chains < kMaxChains) {
            ++chains;
            jump(ctx, state, powers, art, hit);
        }
        const auto same = [&](const ArrowHits::Hit& other) { return other.enemy == hit.enemy; };
        const auto before = powers.hits.begin() + static_cast<std::ptrdiff_t>(i);
        if (std::any_of(powers.hits.begin(), before, same) || enemy->health <= 0.0F) {
            continue; // done with its first hit, or lightning just felled it
        }
        const auto times = std::count_if(before, powers.hits.end(), same);
        if (venom > 0) {
            afflict<Poisoned>(ctx, hit.enemy, [&](Poisoned& status) {
                for (std::ptrdiff_t each = 0; each < times; ++each) {
                    poison(status, venom);
                }
            });
        }
        if (frost > 0) {
            afflict<Chilled>(ctx, hit.enemy, [&](Chilled& status) {
                for (std::ptrdiff_t each = 0; each < times; ++each) {
                    chill(status, frost);
                }
            });
        }
        if (blaze > 0) {
            const auto light = [&](Burning& status) {
                ignite(status, blaze, balance::kBurnSpreads, balance::kBurnSeconds);
            };
            if (ctx.tryGet<const Burning>(hit.enemy) != nullptr) {
                afflict<Burning>(ctx, hit.enemy, light);
            } else {
                // Queued with the fire that spreads, which must not light the same goblin a second time.
                Burning caught;
                light(caught);
                powers.ignitions.emplace_back(hit.enemy, caught);
            }
        }
    }
    powers.hits.clear();
}

// One tick of poison or fire on a goblin; true while the status goes on.
void hurtByStatus(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity entity, Enemy& enemy,
                  f32 damage, Color color, Upgrade source) {
    if (damage > 0.0F && enemy.health > 0.0F) {
        damageEnemy(ctx, state, art, entity, enemy,
                    {.damage = damage, .direct = false, .number = color, .source = source});
    }
}

// Takes a status off once it is over, and its color with it. Not from the dead: they go as a whole.
template <typename Status>
bool settle(ecs::SystemContext& ctx, ecs::Entity entity, Enemy& enemy, const Status& status, Color wash) {
    if (enemy.health <= 0.0F) {
        return false;
    }
    if (over(status)) {
        enemy.wash = kNoWash;
        ctx.commands().remove<Status>(entity);
        return false;
    }
    enemy.wash = wash;
    return true;
}

// Fire passes on from a burning goblin to the nearest few that do not burn.
void spreadFire(ecs::SystemContext& ctx, Powers& powers, ecs::Entity from, const Burning& fire) {
    powers.near.clear();
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), positionOf(ctx, from),
                       balance::kBurnSpreadRadius, kEnemyLayer, powers.near);
    u32 lit = 0;
    for (const ecs::Entity other : powers.near) {
        const Enemy* enemy = ctx.tryGet<const Enemy>(other);
        if (lit >= balance::kBurnSpreadTargets) {
            break;
        }
        const auto queued = [other](const auto& ignition) { return ignition.first == other; };
        if (other == from || enemy == nullptr || enemy->health <= 0.0F ||
            ctx.tryGet<const Burning>(other) != nullptr || std::ranges::any_of(powers.ignitions, queued)) {
            continue;
        }
        Burning caught;
        ignite(caught, fire.level, fire.spreads - 1, balance::kBurnSeconds * 0.6F);
        powers.ignitions.emplace_back(other, caught);
        ++lit;
    }
}

// Bombs (#488): everyone near where a goblin fell is hurt. What these fell does not burst again.
void blasts(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.blastCount == 0) {
        return;
    }
    Powers& powers = ctx.resource<Powers>();
    const Art& art = ctx.resource<const Art>();
    const u32 level = state.taken(Upgrade::Bomb);
    const f32 radius = balance::blastRadius(level);
    for (u32 i = 0; i < state.blastCount; ++i) {
        const Vec2 at = state.blasts[i];
        powers.near.clear();
        scene::queryRadius(ctx.resource<const scene::CollisionState>(), at, radius, kEnemyLayer, powers.near);
        for (const ecs::Entity target : powers.near) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            if (enemy != nullptr && enemy->health > 0.0F) {
                damageEnemy(ctx, state, art, target, *enemy,
                            {.damage = balance::blastDamage(level),
                             .away = positionOf(ctx, target) - at,
                             .number = kBlazeColor,
                             .blast = true,
                             .source = Upgrade::Bomb});
            }
        }
        spawnRemains(ctx, state, art.boom, at, radius * 0.7F, layer::kBurst);
    }
    // One ring for the volley, however many bombs it holds.
    addRipple(state.ripples, state.blasts[0],
              {.reach = radius * balance::kBombRippleReach, .push = balance::kBombRipplePush});
    playSound(ctx, state, art.blast, 0.35F);
    state.shakeRequest += 0.04F;
    state.blastCount = 0;
}

// Sets a goblin alight: strengthens the fire it has, or queues one, as a status that is not there yet cannot
// be added twice in a frame.
void catchFire(ecs::SystemContext& ctx, Powers& powers, ecs::Entity enemy, u32 level, f32 seconds) {
    if (Burning* burning = ctx.tryGet<Burning>(enemy)) {
        if (!over(*burning)) {
            ignite(*burning, level, 0, seconds);
        }
        return;
    }
    const auto queued =
        std::ranges::find(powers.ignitions, enemy, [](const auto& each) { return each.first; });
    if (queued != powers.ignitions.end()) {
        ignite(queued->second, level, 0, seconds);
        return;
    }
    Burning caught;
    ignite(caught, level, 0, seconds);
    powers.ignitions.emplace_back(enemy, caught);
}

// The burning trail (#490): a patch of fire every few steps, which burns out in its time and lights the
// goblins that walk into it.
void trail(ecs::SystemContext& ctx, GameState& state, Powers& powers, const Art& art, f32 dt) {
    const u32 level = state.taken(Upgrade::BurnTrail);
    if (level == 0) {
        return;
    }
    const Vec2 feet = positionOf(ctx, state.player) - Vec2{0.0F, kFeet};
    if (powers.patches < balance::kMaxPatches &&
        teserra::math::length(feet - powers.patchAt) >= balance::kTrailStep) {
        powers.patchAt = feet;
        ++powers.patches;
        ecs::Commands& commands = ctx.commands();
        const ecs::Entity patch = commands.create();
        // Its clip decides the sprite's size, so it is the scale that keeps it small enough to see past.
        const Vec3 size{0.55F, 0.55F, 1.0F};
        commands.add<scene::Transform>(
            patch, scene::Transform{.position = {feet + Vec2{0.0F, 0.2F}, 0.0F}, .scale = size});
        commands.add<scene::SpriteRenderer>(
            patch, scene::SpriteRenderer{.tint = {.r = 1.0F, .g = 0.9F, .b = 0.8F, .a = 0.7F},
                                         .emissive = true,
                                         .layer = layer::kRing});
        // Each starts somewhere in its flicker, so the trail does not burn in step.
        commands.add<scene::SpriteAnimation>(
            patch, scene::SpriteAnimation{.clip = art.fire, .time = state.random()});
        const f32 life = balance::patchSeconds(level);
        constexpr f32 kOut = 0.4F;
        scene::Tween tween;
        static_cast<void>(tween.add(
            scene::TweenTrack::scale(size, Vec3{0.0F}, kOut, teserra::Ease::QuadIn).delayed(life - kOut)));
        commands.add<scene::Tween>(patch, tween);
        commands.add<FirePatch>(patch, FirePatch{.left = life});
        commands.add<HeatSource>(patch, HeatSource{.reach = 0.8F, .push = 1.5F});
        // The patch's scale sizes it, so it shrinks as the fire burns out.
        addNightLight(commands, patch, 2.8F, {.r = 1.0F, .g = 0.55F, .b = 0.15F, .a = 1.0F}, 0.65F);
    }
    powers.trailTimer -= dt;
    const bool lights = powers.trailTimer <= 0.0F;
    if (lights) {
        powers.trailTimer = 0.2F;
    }
    const f32 seconds = balance::trailBurnSeconds(level);
    for (auto [entity, transform, patch] : ctx.view<const scene::Transform, FirePatch>()) {
        patch.left -= dt;
        if (patch.left <= 0.0F) {
            --powers.patches;
            ctx.commands().destroy(entity);
            continue;
        }
        if (!lights) {
            continue;
        }
        powers.near.clear();
        scene::queryRadius(ctx.resource<const scene::CollisionState>(), transform.position2D(),
                           balance::kTrailReach, kEnemyLayer, powers.near);
        for (const ecs::Entity target : powers.near) {
            if (const Enemy* enemy = ctx.tryGet<const Enemy>(target);
                enemy != nullptr && enemy->health > 0.0F) {
                catchFire(ctx, powers, target, level, seconds);
            }
        }
    }
}

// Applies new hits, runs every status and keeps its goblin's color and pace.
void elements(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    Powers& powers = ctx.resource<Powers>();
    const Art& art = ctx.resource<const Art>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (std::vector<Vec2>& spots : powers.spots) {
        spots.clear();
    }
    powers.ignitions.clear();
    applyElements(ctx, state, powers, art);
    trail(ctx, state, powers, art, dt);
    const auto spot = [&](SparkElement element, ecs::Entity entity) {
        powers.spots[static_cast<usize>(element)].push_back(positionOf(ctx, entity));
    };
    for (auto [entity, enemy, status] : ctx.view<Enemy, Poisoned>()) {
        hurtByStatus(ctx, state, art, entity, enemy, tick(status, dt), kVenomColor, Upgrade::Venom);
        if (settle(ctx, entity, enemy, status, kVenomWash)) {
            spot(SparkElement::Venom, entity);
        }
    }
    for (auto [entity, enemy, status] : ctx.view<Enemy, Burning>()) {
        const f32 damage = tick(status, dt);
        if (damage > 0.0F && status.spreads > 0 && enemy.health > 0.0F) {
            spreadFire(ctx, powers, entity, status);
        }
        hurtByStatus(ctx, state, art, entity, enemy, damage, kBlazeColor, Upgrade::Blaze);
        if (settle(ctx, entity, enemy, status, kBlazeWash)) {
            spot(SparkElement::Blaze, entity);
        }
    }
    // Last, so the cold's color is the one that shows.
    for (auto [entity, enemy, animation, status] : ctx.view<Enemy, scene::SpriteAnimation, Chilled>()) {
        tick(status, dt);
        enemy.pace = pace(status);
        animation.speed = enemy.pace;
        const bool frozen = status.frozen > 0.0F;
        // Immune but no longer slowed: its own color.
        const Color wash = frozen ? kFrozenWash : (status.left > 0.0F ? kChillWash : kNoWash);
        if (settle(ctx, entity, enemy, status, wash)) {
            spot(SparkElement::Frost, entity);
        }
    }
    for (const auto& [entity, caught] : powers.ignitions) {
        // The dead go as they are.
        if (const Enemy* enemy = ctx.tryGet<const Enemy>(entity); enemy != nullptr && enemy->health > 0.0F) {
            ctx.commands().add<Burning>(entity, caught);
        }
    }
}

// Sky strike: bolts from above on goblins around the bearer, each hurting those next to where it lands.
void strike(ecs::SystemContext& ctx, GameState& state, Powers& powers, const Art& art, Vec2 center, f32 dt) {
    const u32 level = state.taken(Upgrade::Strike);
    if (level == 0) {
        return;
    }
    powers.strikeTimer -= dt;
    if (powers.strikeTimer > 0.0F) {
        return;
    }
    const auto& grid = ctx.resource<const scene::CollisionState>();
    std::vector<ecs::Entity> around;
    scene::queryRadius(grid, center, balance::kStrikeRange, kEnemyLayer, around);
    if (around.empty()) {
        powers.strikeTimer = 0.0F;
        return;
    }
    powers.strikeTimer = balance::strikeInterval(level);
    const f32 damage =
        balance::strikeDamage(level) * (state.sky.is(Weather::Rain) ? balance::kRainLightning : 1.0F);
    const u32 bolts = std::min(balance::strikes(level), static_cast<u32>(around.size()));
    for (u32 i = 0; i < bolts; ++i) {
        // A different goblin for every bolt.
        const auto left = static_cast<f32>(around.size() - i);
        const usize pick = i + std::min(static_cast<usize>(state.random() * left), around.size() - i - 1);
        std::swap(around[i], around[pick]);
        const Vec2 at = positionOf(ctx, around[i]);
        spawnZap(ctx, powers, art, at + Vec2{0.0F, kStrikeHeight}, at);
        powers.near.clear();
        scene::queryRadius(grid, at, balance::kStrikeSplash, kEnemyLayer, powers.near);
        for (const ecs::Entity target : powers.near) {
            if (Enemy* enemy = ctx.tryGet<Enemy>(target); enemy != nullptr && enemy->health > 0.0F) {
                damageEnemy(ctx, state, art, target, *enemy,
                            {.damage = damage,
                             .away = positionOf(ctx, target) - at,
                             .number = kStormColor,
                             .source = Upgrade::Strike});
            }
        }
    }
    state.shakeRequest += 0.15F;
    playSound(ctx, state, art.blast, 0.5F);
}

// The aura sears what is inside it, twice a second.
void sear(ecs::SystemContext& ctx, GameState& state, Powers& powers, const Art& art, Vec2 center, f32 dt) {
    const u32 level = state.taken(Upgrade::Aura);
    const f32 radius = balance::auraRadius(level);
    for (auto [entity, transform, sprite, circle] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const AuraCircle>()) {
        sprite.visible = level > 0;
        sprite.size = Vec2{radius * 2.0F};
        // Brightest right after a tick.
        sprite.tint.a = 0.3F + (0.4F * std::clamp(powers.auraTimer / balance::kAuraTick, 0.0F, 1.0F));
        transform.setPosition2D(center);
    }
    if (level == 0) {
        return;
    }
    powers.auraTimer -= dt;
    if (powers.auraTimer > 0.0F) {
        return;
    }
    powers.auraTimer = balance::kAuraTick;
    std::vector<ecs::Entity> inside;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), center, radius, kEnemyLayer, inside);
    for (const ecs::Entity target : inside) {
        if (Enemy* enemy = ctx.tryGet<Enemy>(target); enemy != nullptr && enemy->health > 0.0F) {
            damageEnemy(ctx, state, art, target, *enemy,
                        {.damage = balance::auraDamage(level),
                         .direct = false,
                         .number = kBlazeColor,
                         .source = Upgrade::Aura});
        }
    }
}

constexpr Color kShieldColor{.r = 0.45F, .g = 0.8F, .b = 1.0F, .a = 0.7F};

// The shield's ring round the bearer: there while the shield holds, and gently pulsing.
void showShield(ecs::SystemContext& ctx, const GameState& state, Vec2 center) {
    const bool holds = state.taken(Upgrade::Shield) > 0 && state.shieldWait <= 0.0F;
    for (auto [entity, transform, sprite, ring] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const ShieldRing>()) {
        sprite.visible = holds;
        sprite.tint.a = 0.55F + (0.2F * std::sin(state.seconds * 4.0F));
        transform.setPosition2D(center);
    }
}

// The cards that act on their own, and the health leeching gives back.
void cards(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    Powers& powers = ctx.resource<Powers>();
    const Art& art = ctx.resource<const Art>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Vec2 center = positionOf(ctx, state.player);
    strike(ctx, state, powers, art, center, dt);
    sear(ctx, state, powers, art, center, dt);
    showShield(ctx, state, center);
    // Leeched health trickles in, at most so much a second; no more than a second's worth waits.
    const f32 perSecond = balance::leechPerSecond(state.taken(Upgrade::Leech));
    const f32 healed = std::min(state.healBank, perSecond * dt);
    state.health = std::min(state.maxHealth, state.health + (healed * state.boons.healing));
    state.healBank = std::min(state.healBank - healed, perSecond);
}

// Small sparks on goblins with a status and where lightning lands, a few goblins at a time in turn; and the
// bolts fade.
void sparks(ecs::SystemContext& ctx) {
    Powers& powers = ctx.resource<Powers>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, zap] : ctx.view<Zap>()) {
        zap.left -= dt;
        if (zap.left <= 0.0F) {
            ctx.commands().destroy(entity);
            --powers.zaps;
        }
    }
    powers.sparkTimer -= dt;
    const bool due = powers.sparkTimer <= 0.0F;
    if (due) {
        powers.sparkTimer = kSparkEvery;
        ++powers.sparkRound;
    }
    const std::vector<Vec2>& struck = powers.spots[static_cast<usize>(SparkElement::Storm)];
    for (auto [entity, transform, emitter, spark] :
         ctx.view<scene::Transform, scene::ParticleEmitter, const Sparks>()) {
        const std::vector<Vec2>& spots = powers.spots[spark.element];
        const bool storm = spark.element == static_cast<u32>(SparkElement::Storm);
        if (storm) {
            // Lightning sparks at once, where it landed this frame.
            if (spark.index < struck.size()) {
                transform.setPosition2D(struck[spark.index]);
                emitter.burst(6);
            }
        } else if (due && spark.index < spots.size()) {
            const usize turn = (static_cast<usize>(powers.sparkRound) * kSparkEmitters) + spark.index;
            transform.setPosition2D(spots[turn % spots.size()]);
            emitter.burst(1);
        }
    }
    powers.spots[static_cast<usize>(SparkElement::Storm)].clear();
}

} // namespace

void addPowers(scene::Scene& level, const Art& art) {
    ecs::World& world = level.world();
    world.insertResource<ArrowHits>();
    world.insertResource<Powers>();

    // Square pixels: drips of venom fall, frost drifts down, flames rise, lightning flies apart.
    struct Look {
        Color start;
        Color end;
        Vec2 gravity;
        f32 speed;
        f32 lifetime;
    };
    const std::array<Look, kSparkElements> looks{{
        {.start = kVenomColor,
         .end = {.r = 0.1F, .g = 0.4F, .b = 0.05F, .a = 0.0F},
         .gravity = {0.0F, -3.0F},
         .speed = 0.5F,
         .lifetime = 0.5F},
        {.start = {.r = 0.8F, .g = 0.95F, .b = 1.0F, .a = 1.0F},
         .end = {.r = 0.2F, .g = 0.5F, .b = 1.0F, .a = 0.0F},
         .gravity = {0.0F, -1.0F},
         .speed = 0.4F,
         .lifetime = 0.6F},
        {.start = {.r = 1.0F, .g = 0.7F, .b = 0.1F, .a = 1.0F},
         .end = {.r = 0.8F, .g = 0.1F, .b = 0.0F, .a = 0.0F},
         .gravity = {0.0F, 3.0F},
         .speed = 0.4F,
         .lifetime = 0.45F},
        {.start = {.r = 1.0F, .g = 1.0F, .b = 0.8F, .a = 1.0F},
         .end = {.r = 1.0F, .g = 0.7F, .b = 0.1F, .a = 0.0F},
         .gravity = {0.0F, -6.0F},
         .speed = 3.0F,
         .lifetime = 0.25F},
    }};
    for (usize element = 0; element < kSparkElements; ++element) {
        const Look& look = looks[element];
        for (u32 i = 0; i < kSparkEmitters; ++i) {
            const ecs::Entity emitter = level.spawn();
            level.add<scene::Transform>(emitter);
            level.add<scene::ParticleEmitter>(emitter,
                                              scene::ParticleEmitter{.texture = art.white,
                                                                     .rate = 0.0F,
                                                                     .maxParticles = 48,
                                                                     .lifetime = look.lifetime,
                                                                     .speed = look.speed,
                                                                     .speedJitter = look.speed * 0.5F,
                                                                     .spawnArea = {0.25F, 0.3F},
                                                                     .gravity = look.gravity,
                                                                     .startSize = 0.09F,
                                                                     .endSize = 0.05F,
                                                                     .startColor = look.start,
                                                                     .endColor = look.end,
                                                                     .blend = scene::SpriteBlend::Alpha,
                                                                     .emissive = true,
                                                                     .layer = layer::kBurst});
            level.add<Sparks>(emitter, Sparks{.element = static_cast<u32>(element), .index = i});
        }
    }
    const ecs::Entity circle = level.spawn();
    level.add<scene::Transform>(circle);
    level.add<scene::SpriteRenderer>(
        circle, scene::SpriteRenderer{
                    .texture = art.aura, .tint = kBlazeColor, .layer = layer::kRing, .visible = false});
    level.add<AuraCircle>(circle);
    const ecs::Entity shield = level.spawn();
    level.add<scene::Transform>(shield);
    level.add<scene::SpriteRenderer>(shield, scene::SpriteRenderer{.texture = art.ring,
                                                                   .size = Vec2{1.7F},
                                                                   .tint = kShieldColor,
                                                                   .emissive = true,
                                                                   .layer = layer::kRing,
                                                                   .visible = false});
    level.add<ShieldRing>(shield);

    using ecs::Phase;
    auto& systems = level.systems();
    systems.add(Phase::Update, "lantern_elements", elements)
        .writesResource<GameState>()
        .writesResource<ArrowHits>()
        .writesResource<Powers>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<scene::SpriteAnimation>()
        .writes<Enemy>()
        .writes<Spark>()
        .writes<Poisoned>()
        .writes<Burning>()
        .writes<Chilled>()
        .writes<FirePatch>()
        .after("lantern_hit_enemies");
    systems.add(Phase::Update, "lantern_powers", cards)
        .writesResource<GameState>()
        .writesResource<Powers>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<Enemy>()
        .writes<Spark>()
        .reads<AuraCircle>()
        .reads<ShieldRing>()
        .after("lantern_elements");
    systems.add(Phase::Update, "lantern_blasts", blasts)
        .writesResource<GameState>()
        .writesResource<Powers>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<Enemy>()
        .writes<Spark>()
        .after("lantern_powers");
    systems.add(Phase::Update, "lantern_sparks", sparks)
        .writesResource<Powers>()
        .readsResource<scene::Time>()
        .writes<scene::Transform>()
        .writes<scene::ParticleEmitter>()
        .writes<Zap>()
        .reads<Sparks>()
        .after("lantern_powers");
}

void clearPowers(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, zap] : world.view<const Zap>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, patch] : world.view<const FirePatch>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
    for (auto [entity, sprite, circle] : world.view<scene::SpriteRenderer, const AuraCircle>()) {
        sprite.visible = false;
    }
    for (auto [entity, sprite, ring] : world.view<scene::SpriteRenderer, const ShieldRing>()) {
        sprite.visible = false;
    }
    world.resource<ArrowHits>().struck.clear();
    world.resource<Powers>() = Powers{};
}

} // namespace lantern
