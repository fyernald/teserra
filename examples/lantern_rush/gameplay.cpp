#include "gameplay.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
namespace platform = teserra::platform;
using teserra::Color;
using teserra::IVec2;
using teserra::u64;
using teserra::u8;
using teserra::usize;
using teserra::Vec3;

f32 GameState::random() noexcept {
    // xorshift32: deterministic, so smoke runs play the same round every time.
    seed ^= seed << 13U;
    seed ^= seed >> 17U;
    seed ^= seed << 5U;
    return static_cast<f32>(seed >> 8U) / static_cast<f32>(1U << 24U);
}

namespace {

constexpr f32 kBoltSpeed = 14.0F;
constexpr f32 kAimRange = 11.0F;
constexpr u32 kMaxEnemies = 2000;
constexpr u32 kMaxFloating = 48;

// Sprite layers, bottom to top: the ground (0), the lantern's glow, sparks, shades, the bearer, bolts,
// numbers.

constexpr f32 kEmberOrbit = 2.2F;
constexpr u32 kPuffPool = 32;
constexpr f32 kPulseSpeed = 9.0F;
// How long the hurt pose shows after a hit.
constexpr f32 kHurtPoseSeconds = 0.3F;
constexpr f32 kEpicFlashSeconds = 0.6F;
constexpr f32 kEpicFlashAlpha = 0.28F;
// The view's height in world units.
constexpr f32 kViewHeight = 18.0F;
// A hit: how long the enemy flashes white, and the push by kind (units a second), which decays.
constexpr f32 kHitFlashSeconds = 0.09F;
constexpr f32 kKnockShade = 7.0F;
constexpr f32 kKnockBrute = 3.0F;
constexpr f32 kKnockDecay = 12.0F;
constexpr f32 kPopSeconds = 0.14F;

const Color kGold{.r = 1.0F, .g = 0.8F, .b = 0.3F, .a = 1.0F};

Vec2 normalizedOr(Vec2 v, Vec2 fallback) {
    const f32 length = teserra::math::length(v);
    return length > 1.0e-4F ? v / length : fallback;
}

// Plays a sound, at most one every 40 ms: a crowd hit at once would otherwise take every voice of the mixer.
// Level-ups and hurts always play.
void play(ecs::SystemContext& ctx, GameState& state,
          const teserra::assets::Asset<teserra::audio::AudioClip>& clip, f32 volume, bool always = false) {
    if (!always && state.soundTimer > 0.0F) {
        return;
    }
    const auto* audio = ctx.tryResource<const teserra::audio::Audio>();
    if (audio != nullptr && audio->engine != nullptr && clip.isLoaded()) {
        (void)audio->engine->play(clip.get(), {.volume = volume});
        state.soundTimer = 0.04F;
    }
}

Vec2 playerPosition(ecs::SystemContext& ctx, const GameState& state) {
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(state.player);
    return transform != nullptr ? transform->position2D() : Vec2{};
}

// --- Systems, in the order they run in Update -------------------------------------------------------------

void movePlayer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    state.seconds += dt;
    state.hurtCooldown = std::max(0.0F, state.hurtCooldown - dt);
    state.soundTimer -= dt;
    const auto& input = ctx.resource<const platform::Input>();
    Vec2 direction =
        input.axis2D(platform::Key::A, platform::Key::D, platform::Key::S, platform::Key::W) +
        input.axis2D(platform::Key::Left, platform::Key::Right, platform::Key::Down, platform::Key::Up);
    if (const std::optional<u32> pad = input.firstGamepad()) {
        direction += input.stick(*pad, platform::GamepadStick::Left);
    }
    // Holding the left button walks toward the mouse, for a game played with the mouse alone.
    const auto& screen = ctx.resource<const scene::UiScreen>();
    const auto& pointer = ctx.resource<const scene::UiPointer>();
    if (screen.mouseDown && !pointer.overUi) {
        const Vec2 size = scene::uiScreenSize(ctx.resource<const scene::UiSettings>(), screen.outputSize);
        const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
        if (size.y > 0.0F && camera != nullptr) {
            const Vec2 aim = camera->position2D() + ((pointer.position - (size * 0.5F)) * (kViewHeight / size.y));
            const Vec2 offset = aim - playerPosition(ctx, state);
            if (teserra::math::length(offset) > 0.3F) {
                direction += teserra::math::normalize(offset);
            }
        }
    }
    if (state.autoplay) {
        // A slow loop around the arena's center.
        direction = {std::cos(state.seconds * 0.45F), std::sin(state.seconds * 0.3F)};
    }
    if (teserra::math::length(direction) > 1.0F) {
        direction = teserra::math::normalize(direction);
    }
    state.moving = teserra::math::length(direction) > 0.1F;
    if (state.moving) {
        if (std::abs(direction.x) > std::abs(direction.y)) {
            state.facing = direction.x < 0.0F ? Facing::Left : Facing::Right;
        } else {
            state.facing = direction.y < 0.0F ? Facing::Down : Facing::Up;
        }
    }
    if (scene::Transform* transform = ctx.tryGet<scene::Transform>(state.player)) {
        const Vec2 next = transform->position2D() + (direction * state.speed * dt);
        const f32 limit = kArenaHalfSize - 0.5F;
        transform->setPosition2D({std::clamp(next.x, -limit, limit), std::clamp(next.y, -limit, limit)});
    }
}

void followPlayer(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const Vec2 at = playerPosition(ctx, state);
    if (scene::Transform* camera = ctx.tryGet<scene::Transform>(state.camera)) {
        camera->setPosition2D(at);
    }
}

// What each kind of enemy is like; health grows with time (toughness).
struct EnemySpec {
    const Art::Clip* clip;
    balance::EnemyStats stats;
};

EnemySpec specOf(EnemyKind kind, const Art& art) {
    switch (kind) {
        case EnemyKind::Wisp:
            return {.clip = &art.wisp, .stats = balance::kWisp};
        case EnemyKind::Brute:
            return {.clip = &art.brute, .stats = balance::kBrute};
        case EnemyKind::Lord:
            return {.clip = &art.lord, .stats = balance::kLord};
        case EnemyKind::Shade:
            break;
    }
    return {.clip = &art.shade, .stats = balance::kShade};
}

ecs::Entity spawnEnemy(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 around,
                       EnemyKind kind) {
    // On a circle just outside the view (the camera shows about 32 x 18 units).
    const f32 angle = state.random() * 6.2831853F;
    const f32 distance = 19.0F + (state.random() * 4.0F);
    Vec2 at = around + (Vec2{std::cos(angle), std::sin(angle)} * distance);
    at = {std::clamp(at.x, -kArenaHalfSize, kArenaHalfSize),
          std::clamp(at.y, -kArenaHalfSize, kArenaHalfSize)};
    const EnemySpec spec = specOf(kind, art);
    const f32 toughening = std::max(0.0F, state.seconds - balance::kToughnessFrom);
    const f32 health = spec.stats.health * (1.0F + (toughening / balance::kToughnessSeconds));
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity enemy = commands.create();
    commands.add<scene::Transform>(enemy, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(enemy,
                                        scene::SpriteRenderer{.size = Vec2{spec.stats.size}, .layer = 3});
    commands.add<scene::Collider>(
        enemy, scene::Collider{.size = Vec2{spec.stats.size * 0.8F}, .layer = kEnemyLayer, .mask = 0});
    commands.add<Enemy>(enemy, Enemy{.kind = kind,
                                     .health = health,
                                     .maxHealth = health,
                                     .speed = spec.stats.speed + (state.random() * 0.4F),
                                     .xp = spec.stats.xp});
    // Each starts somewhere in its idle, so a crowd does not move in step.
    commands.add<scene::SpriteAnimation>(
        enemy, scene::SpriteAnimation{.clip = *spec.clip, .setSize = false, .time = state.random()});
    if (state.stressEnemies > 0) {
        // Every shade breathes: the tween system at thousands of entities.
        scene::Tween tween;
        static_cast<void>(tween.add(scene::TweenTrack::scale(Vec3{1.0F}, Vec3{1.15F, 1.15F, 1.0F},
                                                             0.4F + (0.4F * state.random()),
                                                             teserra::Ease::SineInOut)
                                        .repeating(scene::TweenMode::PingPong)));
        commands.add<scene::Tween>(enemy, tween);
    }
    ++state.enemies;
    return enemy;
}

// The mix of the crowd by time: shades, then wisps and later brutes.
EnemyKind nextKind(GameState& state) {
    const f32 roll = state.random();
    if (state.seconds > balance::kBrutesFrom && roll < balance::kBruteShare) {
        return EnemyKind::Brute;
    }
    if (state.seconds > balance::kWispsFrom && roll < balance::kWispShare) {
        return EnemyKind::Wisp;
    }
    return EnemyKind::Shade;
}

void spawnWaves(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const Art& art = ctx.resource<const Art>();
    const Vec2 around = playerPosition(ctx, state);
    if (state.stressEnemies > 0) {
        while (state.enemies < state.stressEnemies) {
            spawnEnemy(ctx, state, art, around, EnemyKind::Shade);
        }
        return;
    }
    const f32 perSecond =
        std::min(balance::kSpawnPerSecond + (state.seconds / balance::kSecondsPerExtraSpawn),
                 balance::kMaxSpawnPerSecond);
    state.spawnBudget += perSecond * ctx.resource<const scene::Time>().deltaSeconds();
    while (state.spawnBudget >= 1.0F && state.enemies < kMaxEnemies) {
        state.spawnBudget -= 1.0F;
        spawnEnemy(ctx, state, art, around, nextKind(state));
    }
    // The Shade Lord, one at a time.
    if (state.seconds >= state.nextLordSeconds && state.lord == ecs::Entity{}) {
        state.lord = spawnEnemy(ctx, state, art, around, EnemyKind::Lord);
        state.nextLordSeconds = state.seconds + balance::kLordEverySeconds;
        play(ctx, state, art.lordRoar, 0.8F, true);
        state.shakeRequest += 0.5F;
    }
    state.spawnBudget = std::min(state.spawnBudget, 1.0F);
}

void chase(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Vec2 target = playerPosition(ctx, state);
    const auto& grid = ctx.resource<const scene::CollisionState>();
    const u64 frame = ctx.resource<const scene::Time>().frame();
    std::vector<ecs::Entity> near;
    usize index = 0;
    for (auto [entity, transform, enemy] : ctx.view<scene::Transform, Enemy>()) {
        const Vec2 at = transform.position2D();
        Vec2 step = normalizedOr(target - at, {}) * enemy.speed;
        step += enemy.knock;
        enemy.knock *= std::max(0.0F, 1.0F - (kKnockDecay * dt));
        // A quarter of the crowd each frame pushes away from its neighbors, so the shades spread out instead
        // of collapsing into one point; four frames cover everyone.
        if ((index++ & 3U) == (frame & 3U)) {
            near.clear();
            scene::queryRadius(grid, at, balance::kShade.size * 0.9F, kEnemyLayer, near);
            Vec2 push{};
            for (const ecs::Entity other : near) {
                if (other == entity) {
                    continue;
                }
                if (const scene::Transform* neighbor = ctx.tryGet<const scene::Transform>(other)) {
                    push += normalizedOr(at - neighbor->position2D(), {1.0F, 0.0F});
                }
            }
            step += push * 4.0F;
        }
        transform.setPosition2D(at + (step * dt));
    }
}

void fire(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    state.fireTimer -= ctx.resource<const scene::Time>().deltaSeconds();
    if (state.fireTimer > 0.0F) {
        return;
    }
    // The nearest shade in range.
    const Vec2 from = playerPosition(ctx, state);
    std::vector<ecs::Entity> inRange;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), from, kAimRange, kEnemyLayer, inRange);
    std::optional<Vec2> nearest;
    f32 best = kAimRange * kAimRange;
    for (const ecs::Entity enemy : inRange) {
        if (const scene::Transform* transform = ctx.tryGet<const scene::Transform>(enemy)) {
            const Vec2 offset = transform->position2D() - from;
            const f32 distance = teserra::math::dot(offset, offset);
            if (distance < best) {
                best = distance;
                nearest = offset;
            }
        }
    }
    if (!nearest) {
        state.fireTimer = 0.0F; // fire as soon as something comes in range
        return;
    }
    state.fireTimer = state.fireInterval;
    const Art& art = ctx.resource<const Art>();
    const f32 aim = std::atan2(nearest->y, nearest->x);
    ecs::Commands& commands = ctx.commands();
    for (u32 i = 0; i < state.bolts; ++i) {
        // Extra bolts fan out around the aim.
        const f32 angle = aim + ((static_cast<f32>(i) - (static_cast<f32>(state.bolts - 1) * 0.5F)) * 0.18F);
        const ecs::Entity bolt = commands.create();
        commands.add<scene::Transform>(bolt, scene::Transform{.position = {from, 0.0F}});
        commands.add<scene::SpriteRenderer>(bolt, scene::SpriteRenderer{.texture = art.bolt,
                                                                        .size = Vec2{0.6F},
                                                                        .blend = scene::SpriteBlend::Additive,
                                                                        .layer = 5});
        commands.add<Bolt>(bolt, Bolt{.velocity = Vec2{std::cos(angle), std::sin(angle)} * kBoltSpeed,
                                      .damage = state.damage,
                                      .pierce = state.pierce});
    }
    play(ctx, state, art.shoot, 0.6F);
}

void spawnNumber(ecs::SystemContext& ctx, GameState& state, Vec2 at, f32 damage) {
    if (state.floating >= kMaxFloating) {
        return;
    }
    ++state.floating;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity number = commands.create();
    commands.add<scene::Transform>(number, scene::Transform{.position = {at + Vec2{0.0F, 0.4F}, 0.0F}});
    commands.add<scene::Text>(number, scene::Text{.text = std::format("{:.0f}", damage),
                                                  .size = 0.45F,
                                                  .color = kGold,
                                                  .align = scene::TextAlign::Center,
                                                  .pivot = {0.5F, 0.0F},
                                                  .layer = 6});
    commands.add<Floating>(number);
    // A pop out of the hit, then a drift upward that slows.
    const Vec3 from{at + Vec2{0.0F, 0.4F}, 0.0F};
    scene::Tween tween;
    static_cast<void>(tween.add(scene::TweenTrack::scale(Vec3{1.9F, 1.9F, 1.0F}, Vec3{1.0F}, 0.18F,
                                                         teserra::Ease::BackOut)));
    static_cast<void>(tween.add(
        scene::TweenTrack::position(from, from + Vec3{0.0F, 1.1F, 0.0F}, 0.6F, teserra::Ease::ExpoOut)));
    commands.add<scene::Tween>(number, tween);
}

// A thin health bar over an enemy, children of it so they follow and go with it.
void addHealthBar(ecs::SystemContext& ctx, const Art& art, ecs::Entity owner, f32 size) {
    ecs::Commands& commands = ctx.commands();
    const f32 width = size * 0.8F;
    const Vec3 above{0.0F, (size * 0.5F) + 0.12F, 0.0F};
    const ecs::Entity back = commands.create();
    commands.add<scene::Transform>(back, scene::Transform{.position = above});
    commands.add<scene::SpriteRenderer>(back, scene::SpriteRenderer{.texture = art.white,
                                                                    .size = Vec2{width + 0.06F, 0.16F},
                                                                    .tint = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.8F},
                                                                    .layer = 5});
    commands.add<scene::Parent>(back, scene::Parent{owner});
    const ecs::Entity fill = commands.create();
    commands.add<scene::Transform>(fill, scene::Transform{.position = above - Vec3{width * 0.5F, 0.0F, 0.0F}});
    commands.add<scene::SpriteRenderer>(fill, scene::SpriteRenderer{.texture = art.white,
                                                                    .size = Vec2{width, 0.1F},
                                                                    .pivot = {0.0F, 0.5F},
                                                                    .tint = {.r = 0.9F, .g = 0.12F, .b = 0.1F, .a = 1.0F},
                                                                    .layer = 5,
                                                                    .sortDepth = 1.0F});
    commands.add<scene::Parent>(fill, scene::Parent{owner});
    commands.add<EnemyBar>(fill, EnemyBar{.owner = owner});
}

// Damages a shade and shows the number; at zero health the shade is banished and drops a spark worth its XP.
void damageEnemy(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity target, Enemy& enemy,
                 f32 damage, Vec2 away) {
    enemy.health -= damage;
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(target);
    const Vec2 where = transform != nullptr ? transform->position2D() : Vec2{};
    spawnNumber(ctx, state, where, damage);
    enemy.flash = kHitFlashSeconds;
    if (enemy.kind != EnemyKind::Lord) {
        enemy.knock = normalizedOr(away, {}) * (enemy.kind == EnemyKind::Brute ? kKnockBrute : kKnockShade);
    }
    if (enemy.health > 0.0F) {
        if (!enemy.bar && enemy.kind != EnemyKind::Lord) {
            enemy.bar = true;
            addHealthBar(ctx, art, target, specOf(enemy.kind, art).stats.size);
        }
        return;
    }
    if (enemy.kind == EnemyKind::Brute) {
        state.hitStopRequest = std::max(state.hitStopRequest, 0.04F);
    } else if (enemy.kind == EnemyKind::Lord) {
        state.hitStopRequest = std::max(state.hitStopRequest, 0.22F);
        state.shakeRequest += 0.9F;
    }
    ecs::Commands& commands = ctx.commands();
    commands.destroy(target);
    --state.enemies;
    ++state.kills;
    if (state.puffCount < state.puffs.size()) {
        state.puffs[state.puffCount++] = where;
    }
    const auto dropSpark = [&](Vec2 at, u32 xp) {
        const ecs::Entity spark = commands.create();
        commands.add<scene::Transform>(spark, scene::Transform{.position = {at, 0.0F}});
        commands.add<scene::SpriteRenderer>(
            spark, scene::SpriteRenderer{.size = Vec2{xp > 1 ? 0.9F : 0.6F}, .layer = 2});
        commands.add<scene::Collider>(spark,
                                      scene::Collider{.size = Vec2{0.4F}, .layer = kSparkLayer, .mask = 0});
        commands.add<Spark>(spark, Spark{.xp = xp});
        commands.add<scene::SpriteAnimation>(
            spark, scene::SpriteAnimation{.clip = art.coin, .setSize = false, .time = state.random()});
    };
    if (enemy.kind == EnemyKind::Lord) {
        // A burst of 24 big sparks in a ring.
        for (u32 i = 0; i < 24; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 24.0F;
            dropSpark(
                where + (Vec2{std::cos(angle), std::sin(angle)} * (1.0F + (0.6F * static_cast<f32>(i % 3)))),
                5);
        }
        state.lord = {};
        state.lordFell = true;
        state.lordFellAt = where;
        return;
    }
    dropSpark(where, enemy.xp);
}

void hitEnemies(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const auto& grid = ctx.resource<const scene::CollisionState>();
    const Art& art = ctx.resource<const Art>();
    ecs::Commands& commands = ctx.commands();
    std::vector<ecs::Entity> touched;
    bool hit = false;
    for (auto [entity, transform, bolt] : ctx.view<scene::Transform, Bolt>()) {
        const Vec2 at = transform.position2D() + (bolt.velocity * dt);
        transform.setPosition2D(at);
        bolt.life -= dt;
        bool spent = bolt.life <= 0.0F;
        touched.clear();
        scene::queryRadius(grid, at, 0.4F, kEnemyLayer, touched);
        for (const ecs::Entity target : touched) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            if (spent || enemy == nullptr || enemy->health <= 0.0F || target == bolt.lastHit) {
                continue; // dead already this frame, or the shade this bolt just passed through
            }
            damageEnemy(ctx, state, art, target, *enemy, bolt.damage, bolt.velocity);
            bolt.lastHit = target;
            hit = true;
            if (bolt.pierce == 0) {
                spent = true;
            } else {
                --bolt.pierce;
            }
        }
        if (spent) {
            commands.destroy(entity);
        }
    }
    if (hit) {
        play(ctx, state, art.hit, 0.5F);
    }
}

// Embers circle the bearer and burn the shades they touch, each shade at most once per burn interval.
void burnWithEmbers(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    if (state.embers == 0) {
        return;
    }
    for (auto [entity, enemy] : ctx.view<Enemy>()) {
        enemy.burnCooldown = std::max(0.0F, enemy.burnCooldown - dt);
    }
    state.emberAngle += 3.2F * dt;
    const Vec2 center = playerPosition(ctx, state);
    const auto& grid = ctx.resource<const scene::CollisionState>();
    const Art& art = ctx.resource<const Art>();
    std::vector<ecs::Entity> touched;
    bool hit = false;
    for (auto [entity, transform, ember] : ctx.view<scene::Transform, const Ember>()) {
        const f32 angle =
            state.emberAngle + (6.2831853F * static_cast<f32>(ember.index) / static_cast<f32>(state.embers));
        const Vec2 at = center + (Vec2{std::cos(angle), std::sin(angle)} * kEmberOrbit);
        transform.setPosition2D(at);
        touched.clear();
        scene::queryRadius(grid, at, 0.5F, kEnemyLayer, touched);
        for (const ecs::Entity target : touched) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            if (enemy == nullptr || enemy->health <= 0.0F || enemy->burnCooldown > 0.0F) {
                continue;
            }
            enemy->burnCooldown = balance::kEmberBurnInterval;
            const scene::Transform* burnt = ctx.tryGet<const scene::Transform>(target);
            damageEnemy(ctx, state, art, target, *enemy, state.emberDamage,
                        burnt != nullptr ? burnt->position2D() - center : Vec2{});
            hit = true;
        }
    }
    if (hit) {
        play(ctx, state, art.hit, 0.3F);
    }
}

// Every few seconds a ring of light expands from the bearer and strikes each shade it sweeps over, once.
void pulse(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Art& art = ctx.resource<const Art>();
    ecs::Commands& commands = ctx.commands();
    if (state.pulseLevel > 0) {
        state.pulseTimer -= dt;
        if (state.pulseTimer <= 0.0F) {
            state.pulseTimer = balance::pulseInterval(state.pulseLevel);
            const ecs::Entity ring = commands.create();
            commands.add<scene::Transform>(ring,
                                           scene::Transform{.position = {playerPosition(ctx, state), 0.0F}});
            commands.add<scene::SpriteRenderer>(
                ring, scene::SpriteRenderer{.texture = art.ring,
                                            .size = Vec2{0.1F},
                                            .tint = {.r = 1.0F, .g = 0.9F, .b = 0.6F, .a = 0.9F},
                                            .blend = scene::SpriteBlend::Additive,
                                            .layer = 1});
            commands.add<Pulse>(ring, Pulse{.maxRadius = balance::pulseRadius(state.pulseLevel),
                                            .damage = balance::pulseDamage(state.pulseLevel)});
            play(ctx, state, art.pulse, 0.5F);
            state.shakeRequest += 0.18F;
        }
    }
    const auto& grid = ctx.resource<const scene::CollisionState>();
    std::vector<ecs::Entity> touched;
    for (auto [entity, transform, sprite, ring] :
         ctx.view<const scene::Transform, scene::SpriteRenderer, Pulse>()) {
        const f32 inner = ring.radius;
        ring.radius = std::min(ring.maxRadius, ring.radius + (kPulseSpeed * dt));
        sprite.size = Vec2{ring.radius * 2.0F};
        sprite.tint.a = 0.9F * (1.0F - (ring.radius / ring.maxRadius));
        const Vec2 center = transform.position2D();
        touched.clear();
        scene::queryRadius(grid, center, ring.radius, kEnemyLayer, touched);
        for (const ecs::Entity target : touched) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            const scene::Transform* at = ctx.tryGet<const scene::Transform>(target);
            if (enemy == nullptr || at == nullptr || enemy->health <= 0.0F ||
                teserra::math::length(at->position2D() - center) < inner) {
                continue; // dead, or swept by an earlier frame of this ring
            }
            damageEnemy(ctx, state, art, target, *enemy, ring.damage, at->position2D() - center);
        }
        if (ring.radius >= ring.maxRadius) {
            commands.destroy(entity);
        }
    }
}

// The level-up's cards, and what their rarity sets off: a sound per tier, and for an epic one a burst of
// light around the bearer and a flash across the screen.
bool offerUpgrades(ecs::SystemContext& ctx, GameState& state) {
    state.offer = drawOffer(state.upgradeLevels, [&state] { return state.random(); });
    if (state.offer.count == 0) {
        return false;
    }
    ++state.offerSerial;
    const Art& art = ctx.resource<const Art>();
    play(ctx, state, state.offer.best() == Rarity::Rare ? art.rareOffer : art.levelUp, 0.7F, true);
    if (state.autoplay) {
        std::string line;
        for (u32 i = 0; i < state.offer.count; ++i) {
            const UpgradeSpec& upgrade = kUpgrades[static_cast<usize>(state.offer.choices[i])];
            std::format_to(std::back_inserter(line), "{}{} '{}'", i == 0 ? "" : ", ",
                           kRarities[static_cast<usize>(upgrade.rarity)].name, upgrade.text);
        }
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush offer at level {}: {}", state.level, line);
    }
    return true;
}

void collectSparks(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Vec2 player = playerPosition(ctx, state);
    // Sparks inside the pickup radius start flying to the player.
    std::vector<ecs::Entity> inReach;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), player, state.pickupRadius, kSparkLayer,
                       inReach);
    for (const ecs::Entity entity : inReach) {
        if (Spark* spark = ctx.tryGet<Spark>(entity)) {
            spark->homing = true;
        }
    }
    bool collected = false;
    for (auto [entity, transform, spark] : ctx.view<scene::Transform, Spark>()) {
        if (spark.popping >= 0.0F) {
            // Squashing on the bearer.
            transform.setPosition2D(player);
            spark.popping -= dt;
            if (spark.popping < 0.0F) {
                ctx.commands().destroy(entity);
            }
            continue;
        }
        if (!spark.homing) {
            continue;
        }
        const Vec2 offset = player - transform.position2D();
        const f32 distance = teserra::math::length(offset);
        if (distance < 0.4F) {
            spark.popping = kPopSeconds;
            scene::Tween tween;
            static_cast<void>(tween.add(scene::TweenTrack::scale(Vec3{1.7F, 0.5F, 1.0F}, Vec3{0.3F, 1.6F, 1.0F},
                                                                 kPopSeconds, teserra::Ease::QuadOut)));
            ctx.commands().add<scene::Tween>(entity, tween);
            ctx.commands().remove<scene::Collider>(entity);
            state.xp += spark.xp;
            collected = true;
            continue;
        }
        transform.setPosition2D(transform.position2D() +
                                (offset / distance * std::min(distance, 12.0F * dt)));
    }
    const Art& art = ctx.resource<const Art>();
    if (collected) {
        play(ctx, state, art.pickup, 0.5F);
    }
    if (state.xp >= state.xpForNextLevel() && state.stressEnemies == 0) { // a stress run never pauses
        state.xp -= state.xpForNextLevel();
        ++state.level;
        if (offerUpgrades(ctx, state)) {
            state.phase = RoundPhase::LevelUp;
        } else {
            state.health = std::min(state.maxHealth, state.health + balance::kMaxedHeal);
            play(ctx, state, art.levelUp, 0.7F, true);
        }
    }
}

void hurtPlayer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.hurtCooldown > 0.0F || state.stressEnemies > 0 ||
        state.autoplay) {
        return;
    }
    std::vector<ecs::Entity> touching;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), playerPosition(ctx, state), 0.5F,
                       kEnemyLayer, touching);
    if (touching.empty()) {
        return;
    }
    const auto crowd = static_cast<f32>(std::min<usize>(touching.size(), balance::kContactCrowd));
    state.health -= balance::kContactDamage + (balance::kContactDamagePerShade * crowd);
    state.hurtCooldown = balance::kHurtCooldown;
    play(ctx, state, ctx.resource<const Art>().hurt, 0.8F, true);
    state.shakeRequest += 0.45F;
    if (state.health <= 0.0F) {
        state.health = 0.0F;
        state.phase = RoundPhase::GameOver;
        state.bestSeconds = std::max(state.bestSeconds, state.seconds);
        state.bestKills = std::max(state.bestKills, state.kills);
    }
}

// Hands this frame's banish spots to the puff emitters, one each, round the pool: an emitter moves there and
// bursts; its particles live in the world, so the puffs it made before stay where they were.
void puffSmoke(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    for (auto [entity, transform, emitter, puff] :
         ctx.view<scene::Transform, scene::ParticleEmitter, const Puff>()) {
        if (puff.lord) {
            if (state.lordFell) {
                transform.setPosition2D(state.lordFellAt);
                emitter.burst(160);
            }
            continue;
        }
        if (puff.epic) {
            if (state.epicBurst) {
                transform.setPosition2D(playerPosition(ctx, state));
                emitter.burst(150);
            }
            continue;
        }
        // Spots beyond the pool's size share emitters; the pool is large enough that few do.
        for (u32 spot = puff.index; spot < state.puffCount; spot += kPuffPool) {
            transform.setPosition2D(state.puffs[spot]);
            emitter.burst(10);
        }
    }
    state.puffCount = 0;
    state.lordFell = false;
    state.epicBurst = false;
}

// The epic flash: a purple veil across the view that fades out, over the world and under the text.
void screenFlash(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    state.flashSeconds =
        std::max(0.0F, state.flashSeconds - ctx.resource<const scene::Time>().unscaledDeltaSeconds());
    const f32 left = state.flashSeconds / kEpicFlashSeconds;
    Color color = kRarities[static_cast<usize>(Rarity::Epic)].color;
    color.a = kEpicFlashAlpha * left * left;
    for (auto [entity, sprite, flash] : ctx.view<scene::SpriteRenderer, const ScreenFlash>()) {
        sprite.tint = color;
        sprite.visible = left > 0.0F;
    }
}

void floatNumbers(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, text, floating] : ctx.view<scene::Text, Floating>()) {
        floating.life -= dt;
        text.color.a = std::clamp(floating.life / 0.3F, 0.0F, 1.0F);
        if (floating.life <= 0.0F) {
            ctx.commands().destroy(entity);
            --state.floating;
        }
    }
}

// The white flash of hit enemies, the bearer's red flash and flicker when hurt, and the enemies' health bars.
void hitLooks(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, enemy, sprite] : ctx.view<Enemy, scene::SpriteRenderer>()) {
        if (enemy.flash > 0.0F) {
            enemy.flash -= dt;
            sprite.flash.a = enemy.flash > 0.0F ? 1.0F : 0.0F;
        }
    }
    if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(state.player)) {
        const bool struck = state.hurtCooldown > balance::kHurtCooldown - 0.12F;
        sprite->flash = {.r = 1.0F, .g = 0.1F, .b = 0.1F, .a = struck ? 0.85F : 0.0F};
        // The bearer flickers while safe after a hit.
        const bool flicker =
            state.hurtCooldown > 0.0F && (static_cast<int>(state.hurtCooldown * 20.0F) % 2 == 0);
        sprite->tint.a = flicker ? 0.3F : 1.0F;
    }
    for (auto [entity, transform, bar] : ctx.view<scene::Transform, const EnemyBar>()) {
        if (const Enemy* owner = ctx.tryGet<const Enemy>(bar.owner)) {
            transform.scale.x = std::clamp(owner->health / owner->maxHealth, 0.0F, 1.0F);
        }
    }
}

// Game time and the camera: menus stop or slow time, hits freeze it for a moment and shake the view, and an
// epic card's arrival is celebrated.
void feel(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    scene::Time& time = ctx.resource<scene::Time>();
    f32 scale = 1.0F;
    if (state.phase == RoundPhase::Paused) {
        scale = 0.0F;
    } else if (state.phase == RoundPhase::LevelUp) {
        // The level-up stops the world; an epic reveal lets it crawl while its burst flies.
        scale = state.flashSeconds > 0.0F ? 0.25F : 0.0F;
    }
    time.setTimeScale(scale);
    if (state.epicReveal) {
        state.epicReveal = false;
        state.epicBurst = true;
        state.flashSeconds = kEpicFlashSeconds;
        state.shakeRequest += 0.5F;
        play(ctx, state, ctx.resource<const Art>().epicOffer, 0.9F, true);
    }
    if (state.hitStopRequest > 0.0F) {
        time.hitStop(state.hitStopRequest);
        state.hitStopRequest = 0.0F;
    }
    if (state.shakeRequest > 0.0F) {
        if (scene::CameraShake* shake = ctx.tryGet<scene::CameraShake>(state.camera)) {
            shake->add(state.shakeRequest);
        }
        state.shakeRequest = 0.0F;
    }
}

// The bearer's clip follows what it does and where it looks; a new one starts from its first frame.
void animateBearer(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    scene::SpriteAnimation* animation = ctx.tryGet<scene::SpriteAnimation>(state.player);
    if (animation == nullptr) {
        return;
    }
    BearerPose pose = BearerPose::Idle;
    if (state.phase == RoundPhase::GameOver) {
        pose = BearerPose::Death;
    } else if (state.hurtCooldown > balance::kHurtCooldown - kHurtPoseSeconds) {
        pose = BearerPose::Hurt;
    } else if (state.moving && state.phase == RoundPhase::Playing) {
        pose = BearerPose::Walk;
    }
    const Art::Clip& clip = ctx.resource<const Art>().bearerClip(pose, state.facing);
    if (animation->clip != clip) {
        animation->clip = clip;
        animation->play();
    }
}

} // namespace

void buildArena(scene::Scene& level, const Art& art, u32 stressEnemies, bool autoplay) {
    ecs::World& world = level.world();
    // A demo and a stress run start at once; a player starts on the title screen.
    GameState state{.phase = autoplay || stressEnemies > 0 ? RoundPhase::Playing : RoundPhase::Title,
                    .stressEnemies = stressEnemies,
                    .autoplay = autoplay};

    // The ground: plain stone with speckled, cracked and bricked tiles scattered over it.
    scene::Tilemap map;
    scene::TilemapLayer& ground = map.addLayer("ground");
    const auto half = static_cast<int>(kArenaHalfSize);
    for (int y = -half; y < half; ++y) {
        for (int x = -half; x < half; ++x) {
            // The same pattern every run: a hash of the cell picks the variant.
            const u32 hash =
                (static_cast<u32>(x + half) * 73856093U) ^ (static_cast<u32>(y + half) * 19349663U);
            const u32 roll = (hash >> 4U) % 100U;
            ground.setTile(IVec2{x, y}, roll < 76U ? 1U : (roll < 84U ? 2U : (roll < 92U ? 3U : 4U)));
        }
    }
    const ecs::Entity arena = level.spawn();
    level.add<scene::Transform>(arena);
    level.add<scene::Tilemap>(arena, std::move(map));
    // Darkened, so the lantern's light and the crowd stand out.
    level.add<scene::TilemapRenderer>(
        arena, scene::TilemapRenderer{.tileset = art.ground, .tint = {.r = 0.45F, .g = 0.45F, .b = 0.5F}});

    state.player = level.spawn();
    level.add<scene::Transform>(state.player);
    // 32 texels at 16 per unit: the bearer's cell is two units, its body about one.
    level.add<scene::SpriteRenderer>(state.player, scene::SpriteRenderer{.size = Vec2{2.0F}, .layer = 4});
    level.add<scene::Collider>(state.player,
                               scene::Collider{.size = Vec2{0.7F}, .layer = kPlayerLayer, .mask = 0});
    level.add<Player>(state.player);
    level.add<scene::SpriteAnimation>(
        state.player,
        scene::SpriteAnimation{.clip = art.bearerClip(BearerPose::Idle, Facing::Down), .setSize = false});
    // The lantern's light: a large soft glow that rides on the bearer.
    const ecs::Entity glow = level.spawn();
    level.add<scene::Transform>(glow);
    level.add<scene::SpriteRenderer>(
        glow, scene::SpriteRenderer{.texture = art.glow,
                                    .size = Vec2{9.0F},
                                    .tint = {.r = 1.0F, .g = 0.75F, .b = 0.4F, .a = 0.35F},
                                    .blend = scene::SpriteBlend::Additive,
                                    .layer = 1});
    scene::setParent(world, glow, state.player);

    state.camera = level.spawn();
    level.add<scene::Transform>(state.camera);
    level.add<scene::CameraShake>(state.camera, scene::CameraShake{.maxOffset = 0.5F, .maxRoll = 0.03F});
    level.add<scene::Camera>(state.camera,
                             scene::Camera{.projection = scene::Orthographic{.height = kViewHeight},
                                           .clearColor = {.r = 0.003F, .g = 0.003F, .b = 0.006F, .a = 1.0F}});

    // The puff pool: dark smoke where shades are banished, and a great flare for the Shade Lord.
    for (u32 i = 0; i < kPuffPool; ++i) {
        const ecs::Entity puff = level.spawn();
        level.add<scene::Transform>(puff);
        level.add<scene::ParticleEmitter>(
            puff, scene::ParticleEmitter{.texture = art.glow,
                                         .rate = 0.0F,
                                         .maxParticles = 64,
                                         .lifetime = 0.55F,
                                         .lifetimeJitter = 0.15F,
                                         .speed = 1.6F,
                                         .speedJitter = 0.8F,
                                         .drag = 2.5F,
                                         .startSize = 0.7F,
                                         .endSize = 1.3F,
                                         .startColor = {.r = 0.35F, .g = 0.25F, .b = 0.55F, .a = 0.55F},
                                         .endColor = {.r = 0.1F, .g = 0.05F, .b = 0.2F, .a = 0.0F},
                                         .blend = scene::SpriteBlend::Alpha,
                                         .layer = 2});
        level.add<Puff>(puff, Puff{.index = i});
    }
    const ecs::Entity flare = level.spawn();
    level.add<scene::Transform>(flare);
    level.add<scene::ParticleEmitter>(
        flare, scene::ParticleEmitter{.texture = art.glow,
                                      .rate = 0.0F,
                                      .maxParticles = 200,
                                      .lifetime = 1.2F,
                                      .lifetimeJitter = 0.4F,
                                      .speed = 7.0F,
                                      .speedJitter = 3.0F,
                                      .drag = 1.8F,
                                      .startSize = 0.9F,
                                      .endSize = 0.1F,
                                      .startColor = {.r = 1.0F, .g = 0.85F, .b = 0.5F, .a = 1.0F},
                                      .endColor = {.r = 1.0F, .g = 0.3F, .b = 0.1F, .a = 0.0F},
                                      .layer = 5});
    level.add<Puff>(flare, Puff{.lord = true});
    const ecs::Entity epic = level.spawn();
    level.add<scene::Transform>(epic);
    level.add<scene::ParticleEmitter>(
        epic, scene::ParticleEmitter{.texture = art.glow,
                                     .rate = 0.0F,
                                     .maxParticles = 160,
                                     .lifetime = 0.9F,
                                     .lifetimeJitter = 0.3F,
                                     .speed = 8.0F,
                                     .speedJitter = 3.0F,
                                     .drag = 2.5F,
                                     .startSize = 1.0F,
                                     .endSize = 0.1F,
                                     .startColor = {.r = 0.85F, .g = 0.4F, .b = 1.0F, .a = 1.0F},
                                     .endColor = {.r = 0.35F, .g = 0.1F, .b = 1.0F, .a = 0.0F},
                                     .layer = 7});
    level.add<Puff>(epic, Puff{.epic = true});
    const ecs::Entity veil = level.spawn();
    level.add<scene::Transform>(veil);
    level.add<scene::SpriteRenderer>(veil, scene::SpriteRenderer{.texture = art.white,
                                                                 .size = Vec2{40.0F, 24.0F},
                                                                 .blend = scene::SpriteBlend::Additive,
                                                                 .layer = 18,
                                                                 .visible = false});
    level.add<ScreenFlash>(veil);
    scene::setParent(world, veil, state.camera);
    // The music, looping on the Music bus for the whole session.
    const ecs::Entity music = level.spawn();
    level.add<scene::AudioSource>(
        music, scene::AudioSource{
                   .clip = art.music, .bus = teserra::audio::Bus::Music, .volume = 0.5F, .loop = true});
    world.insertResource<GameState>(state);
    world.insertResource<Art>(art);
    if (autoplay) {
        startAutoplay(world);
    }
    // 2-unit cells hold about four shades each when they crowd.
    world.insertResource<scene::CollisionSettings>(scene::CollisionSettings{.cellSize = 2.0F});

    using ecs::Phase;
    auto& systems = level.systems();
    systems.add(Phase::Update, "lantern_move_player", movePlayer)
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .readsResource<platform::Input>()
        .readsResource<scene::UiScreen>()
        .readsResource<scene::UiSettings>()
        .readsResource<scene::UiPointer>()
        .writes<scene::Transform>();
    systems.add(Phase::Update, "lantern_follow_player", followPlayer)
        .readsResource<GameState>()
        .writes<scene::Transform>()
        .after("lantern_move_player");
    systems.add(Phase::Update, "lantern_spawn_waves", spawnWaves)
        .writesResource<GameState>()
        .readsResource<teserra::audio::Audio>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .reads<scene::Transform>()
        .after("lantern_follow_player");
    systems.add(Phase::Update, "lantern_chase", chase)
        .readsResource<GameState>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .writes<scene::Transform>()
        .writes<Enemy>()
        .after("lantern_spawn_waves");
    systems.add(Phase::Update, "lantern_fire", fire)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .after("lantern_chase");
    systems.add(Phase::Update, "lantern_hit_enemies", hitEnemies)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Bolt>()
        .writes<Enemy>()
        .after("lantern_fire");
    systems.add(Phase::Update, "lantern_embers", burnWithEmbers)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Enemy>()
        .reads<Ember>()
        .after("lantern_hit_enemies");
    systems.add(Phase::Update, "lantern_pulse", pulse)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<Enemy>()
        .writes<Pulse>()
        .after("lantern_embers");
    systems.add(Phase::Update, "lantern_collect_sparks", collectSparks)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Spark>()
        .writes<scene::Collider>()
        .after("lantern_pulse");
    systems.add(Phase::Update, "lantern_hurt_player", hurtPlayer)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .after("lantern_collect_sparks");
    systems.add(Phase::Update, "lantern_puff_smoke", puffSmoke)
        .writesResource<GameState>()
        .writes<scene::Transform>()
        .writes<scene::ParticleEmitter>()
        .reads<Puff>()
        .after("lantern_hurt_player");
    systems.add(Phase::Update, "lantern_float_numbers", floatNumbers)
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .writes<scene::Text>()
        .writes<Floating>()
        .after("lantern_puff_smoke");
    systems.add(Phase::Update, "lantern_hit_looks", hitLooks)
        .readsResource<GameState>()
        .readsResource<scene::Time>()
        .writes<Enemy>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::Transform>()
        .reads<EnemyBar>()
        .after("lantern_float_numbers");
    systems.add(Phase::Update, "lantern_screen_flash", screenFlash)
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .writes<scene::SpriteRenderer>()
        .reads<ScreenFlash>()
        .after("lantern_hit_looks");
    systems.add(Phase::Update, "lantern_animate_bearer", animateBearer)
        .readsResource<GameState>()
        .readsResource<Art>()
        .writes<scene::SpriteAnimation>()
        .after("lantern_hit_looks");
    systems.add(Phase::Update, "lantern_feel", feel)
        .writesResource<GameState>()
        .writesResource<scene::Time>()
        .readsResource<Art>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::CameraShake>()
        .after("lantern_screen_flash");
}

namespace {

void applyUpgrade(ecs::World& world, GameState& state, Upgrade upgrade) {
    ++state.upgradeLevels[static_cast<usize>(upgrade)];
    switch (upgrade) {
        case Upgrade::Damage:
            state.damage *= balance::kDamageStep;
            break;
        case Upgrade::FireRate:
            state.fireInterval *= balance::kFireIntervalStep;
            break;
        case Upgrade::ExtraBolt:
            ++state.bolts;
            break;
        case Upgrade::Speed:
            state.speed *= balance::kSpeedStep;
            break;
        case Upgrade::Reach:
            state.pickupRadius *= balance::kReachStep;
            break;
        case Upgrade::Pierce:
            ++state.pierce;
            break;
        case Upgrade::Vigor:
            state.maxHealth += balance::kVigorHealth;
            state.health = std::min(state.maxHealth, state.health + balance::kVigorHeal);
            break;
        case Upgrade::Embers: {
            // One more ember; they share the circle evenly.
            const ecs::Entity ember = world.create();
            world.add<scene::Transform>(ember);
            world.add<scene::SpriteRenderer>(ember,
                                             scene::SpriteRenderer{.texture = world.resource<Art>().ember,
                                                                   .size = Vec2{0.7F},
                                                                   .blend = scene::SpriteBlend::Additive,
                                                                   .layer = 5});
            world.add<Ember>(ember, Ember{.index = state.embers});
            // A faint trail of sparks behind it, left in the world as it circles.
            world.add<scene::ParticleEmitter>(
                ember, scene::ParticleEmitter{.texture = world.resource<Art>().glow,
                                              .rate = 45.0F,
                                              .maxParticles = 48,
                                              .lifetime = 0.35F,
                                              .speed = 0.3F,
                                              .startSize = 0.45F,
                                              .endSize = 0.05F,
                                              .startColor = {.r = 1.0F, .g = 0.55F, .b = 0.15F, .a = 0.6F},
                                              .endColor = {.r = 1.0F, .g = 0.2F, .b = 0.0F, .a = 0.0F},
                                              .layer = 4});
            ++state.embers;
            state.emberDamage =
                balance::kEmberDamage + (balance::kEmberDamagePerExtra * static_cast<f32>(state.embers - 1));
            break;
        }
        case Upgrade::Pulse:
            ++state.pulseLevel;
            state.pulseTimer = std::min(state.pulseTimer, 0.5F);
            break;
        case Upgrade::Count:
            break;
    }
}

} // namespace

void chooseUpgrade(ecs::World& world, usize index) {
    GameState& state = world.resource<GameState>();
    if (state.phase != RoundPhase::LevelUp || index >= state.offer.count) {
        return;
    }
    applyUpgrade(world, state, state.offer.choices[index]);
    state.phase = RoundPhase::Playing;
}

void startAutoplay(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    // Every weapon from the start, so a demo (and a smoke run) shows them all.
    applyUpgrade(world, state, Upgrade::Embers);
    applyUpgrade(world, state, Upgrade::Embers);
    applyUpgrade(world, state, Upgrade::Pulse);
    state.nextLordSeconds = 8.0F; // the Shade Lord early, so a demo (and a smoke run) meets it
}

void restart(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, enemy] : world.view<const Enemy>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, bar] : world.view<const EnemyBar>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, bolt] : world.view<const Bolt>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, spark] : world.view<const Spark>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, floating] : world.view<const Floating>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, ember] : world.view<const Ember>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, ring] : world.view<const Pulse>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
    const GameState old = world.resource<GameState>();
    world.resource<GameState>() = GameState{.player = old.player,
                                            .camera = old.camera,
                                            .bestSeconds = old.bestSeconds,
                                            .bestKills = old.bestKills,
                                            .seed = old.seed,
                                            .offerSerial = old.offerSerial,
                                            .muted = old.muted,
                                            .musicVolume = old.musicVolume,
                                            .effectsVolume = old.effectsVolume,
                                            .stressEnemies = old.stressEnemies,
                                            .autoplay = old.autoplay};
    if (old.autoplay) {
        startAutoplay(world);
    }
    if (auto* transform = world.tryGet<scene::Transform>(old.player)) {
        transform->setPosition2D({});
    }
}

} // namespace lantern
