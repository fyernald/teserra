#include "gameplay.hpp"

#include "chief.hpp"
#include "combat.hpp"
#include "omens.hpp"
#include "wall.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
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
/// How long a felled goblin takes to fall apart.
constexpr f32 kCrumbleSeconds = 0.45F;

constexpr f32 kEmberOrbit = 2.0F;
constexpr u32 kPuffPool = 32;
constexpr f32 kPulseSpeed = 9.0F;
// How long the shooting clip takes: eight frames at 24 a second.
constexpr f32 kShootSeconds = 8.0F / 24.0F;
constexpr f32 kEpicFlashSeconds = 0.6F;
constexpr f32 kEpicFlashAlpha = 0.5F;
// A hit: how long the enemy flashes white, and the push by kind (units a second), which decays.
constexpr f32 kHitFlashSeconds = 0.09F;
constexpr f32 kKnockShade = 7.0F;
constexpr f32 kKnockBrute = 3.0F;
constexpr f32 kKnockDecay = 12.0F;
// The width of the bearer's feet, for walking.
// The room a bag needs where it is left, so that none lies in the water or inside a wall.
constexpr f32 kGoldWidth = 0.3F;
constexpr f32 kGoldFeet = 0.2F;
// How near a trunk something has to come to shake the tree.
constexpr f32 kBrush = 1.15F;
// Goblins closer than this head straight for the bearer instead of following the flow field.
constexpr f32 kDirectRange = 1.5F;
// How fast crowding goblins are pushed apart at most, in units a second.
constexpr f32 kPushSpeed = 6.0F;
// The neighbors a goblin is pushed out of at most.
constexpr u32 kNeighbors = 8;
// How a goblin weighs the way, its neighbors and their pace, and how fast it turns.
constexpr scene::CrowdSteering kSteering{.flow = 1.0F,
                                         .separation = 0.9F,
                                         .alignment = 0.35F,
                                         .cohesion = 0.1F,
                                         .spacing = 0.15F,
                                         .sight = 1.5F,
                                         .maxNeighbors = 10};
constexpr f32 kTurnRate = 10.0F;
// What a full cell costs the flow field, and how often that is looked at.
constexpr scene::CrowdCongestion kCongestion{.freeBodies = 1, .costPerBody = 5, .maxCost = 100};
constexpr f32 kCongestionEvery = 0.25F;
// The edge markers, and their colors for chests and for the chief and what it leaves (#471).
constexpr u32 kMarkers = 4;
const Color kChestMarker{.r = 1.0F, .g = 0.65F, .b = 0.05F, .a = 1.0F};
const Color kBossMarker{.r = 1.0F, .g = 0.08F, .b = 0.05F, .a = 1.0F};
const Color kRuneMarker{.r = 0.1F, .g = 0.55F, .b = 1.0F, .a = 1.0F};
const Color kTreasureMarker{.r = 1.0F, .g = 1.0F, .b = 0.15F, .a = 1.0F};
// The sea around the island, the color of the pack's water (#47ABA9), linear.
/// A chief's clone is a little paler than the chief, and not quite solid (#516).
const Color kDecoyTint{.r = 0.78F, .g = 0.9F, .b = 1.0F, .a = 0.85F};
const Color kSea{.r = 0.063F, .g = 0.407F, .b = 0.397F, .a = 1.0F};

Vec2 normalizedOr(Vec2 v, Vec2 fallback) {
    const f32 length = teserra::math::length(v);
    return length > 1.0e-4F ? v / length : fallback;
}

Vec2 playerPosition(ecs::SystemContext& ctx, const GameState& state) {
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(state.player);
    return transform != nullptr ? transform->position2D() : Vec2{};
}

// --- Systems, in the order they run in Update -------------------------------------------------------------

// The island's walls, for whatever walks or flies; nullptr before it is there.
const scene::Tilemap* mapOf(ecs::SystemContext& ctx, const Island& island) {
    return ctx.tryGet<const scene::Tilemap>(island.map);
}

// The way to the demo's goal, built on a worker: a search of the whole island takes too long for a frame
// (#507).
Vec2 alongWay(Island& island, Vec2 feet, teserra::JobSystem* jobs) {
    island.wander->update(island.walk, island.wanderTo, jobs);
    const scene::FlowField& field = island.wander->field();
    return field.empty() ? Vec2{} : field.sample(feet);
}

// The demo's bearer strolls to one place after another around the start, along the walkable way there.
Vec2 wander(GameState& state, Island& island, Vec2 at, f32 dt, teserra::JobSystem* jobs) {
    const Vec2 feet = footing(at, kFeet);
    island.wanderSeconds -= dt;
    if (!state.lootAt && state.chaseGoal) {
        // After the treasure goblin (#498).
        if (teserra::math::length(island.wanderTo - *state.chaseGoal) > 1.0F) {
            island.wanderTo = *state.chaseGoal;
        }
        return alongWay(island, feet, jobs);
    }
    if (!state.lootAt && state.runeGoal) {
        // To the rune, and there it stands and waits (#494).
        if (teserra::math::length(*state.runeGoal - feet) < 1.0F) {
            return Vec2{0.0F};
        }
        if (teserra::math::length(island.wanderTo - *state.runeGoal) > 0.5F) {
            island.wanderTo = *state.runeGoal;
        }
        return alongWay(island, feet, jobs);
    }
    if (state.lootAt && teserra::math::length(island.wanderTo - footing(*state.lootAt, kFeet)) > 0.5F) {
        island.wanderTo = footing(*state.lootAt, kFeet);
        island.wanderSeconds = 12.0F;
    }
    if (island.wanderSeconds <= 0.0F || teserra::math::length(island.wanderTo - feet) < 1.0F) {
        for (int tries = 0; tries < 20; ++tries) {
            const Vec2 to =
                island.spawn + Vec2{(state.random() - 0.5F) * 40.0F, (state.random() - 0.5F) * 24.0F};
            if (!island.walk.blocked(island.walk.cellAt(to))) {
                island.wanderTo = to;
                island.wanderSeconds = 12.0F;
                break;
            }
        }
    }
    return alongWay(island, feet, jobs);
}

void movePlayer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    state.seconds += dt;
    state.hurtCooldown = std::max(0.0F, state.hurtCooldown - dt);
    state.shieldWait = std::max(0.0F, state.shieldWait - dt);
    ageRipples(state.ripples, dt);
    state.shootSeconds = std::max(0.0F, state.shootSeconds - dt);
    const auto& input = ctx.resource<const platform::Input>();
    Vec2 direction =
        input.axis2D(platform::Key::A, platform::Key::D, platform::Key::S, platform::Key::W) +
        input.axis2D(platform::Key::Left, platform::Key::Right, platform::Key::Down, platform::Key::Up);
    if (const std::optional<u32> pad = input.firstGamepad()) {
        direction += input.stick(*pad, platform::GamepadStick::Left);
    }
    // Holding the left button walks toward the mouse, for a game played with the mouse alone; the right one
    // dashes toward it.
    const auto& screen = ctx.resource<const scene::UiScreen>();
    const auto& pointer = ctx.resource<const scene::UiPointer>();
    const bool clicked = input.wasPressed(platform::MouseButton::Right) && !pointer.overUi;
    Vec2 toPointer{0.0F};
    if ((screen.mouseDown && !pointer.overUi) || clicked) {
        if (const std::optional<Vec2> aim = cursorOnGround(ctx, state)) {
            const Vec2 offset = *aim - playerPosition(ctx, state);
            if (teserra::math::length(offset) > 0.3F) {
                toPointer = teserra::math::normalize(offset);
            }
        }
    }
    if (screen.mouseDown && !pointer.overUi) {
        direction += toPointer;
    }
    const std::optional<u32> pad = input.firstGamepad();
    const bool dashPressed = input.wasPressed(platform::Key::Space) || clicked ||
                             (pad && input.wasPressed(*pad, platform::GamepadButton::South));
    Island& island = ctx.resource<Island>();
    if (state.autoplay) {
        direction = wander(state, island, playerPosition(ctx, state), dt, ctx.jobs());
    }
    if (teserra::math::length(direction) > 1.0F) {
        direction = teserra::math::normalize(direction);
    }
    state.moving = teserra::math::length(direction) > 0.1F;
    state.walkWay = state.moving ? direction : Vec2{};
    if (state.moving && std::abs(direction.x) > 0.1F) {
        state.facing = direction.x < 0.0F ? Facing::Left : Facing::Right;
    }
    const scene::Tilemap* map = mapOf(ctx, island);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    scene::Transform* transform = ctx.tryGet<scene::Transform>(state.player);
    if (walls == nullptr || transform == nullptr) {
        return;
    }
    // Space, the gamepad's A or a right click dashes the way the bearer walks (or faces, standing); the demo
    // dashes whenever it can.
    state.dash.cool((state.sky.is(Weather::Wind) ? dt * balance::kWindDashRecovery : dt) *
                    state.boons.dashRecovery);
    if (dashPressed || (state.autoplay && (state.moving || !state.runeGoal || state.chaseGoal))) {
        Vec2 way = clicked ? toPointer : direction;
        if (teserra::math::length(way) < 0.1F) {
            way = {state.facing == Facing::Left ? -1.0F : 1.0F, 0.0F};
        }
        if (state.dash.start(way)) {
            ++state.dashes;
            playSound(ctx, state, ctx.resource<const Art>().dash);
        }
    }
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    const f32 pace = state.speed * state.boons.speed *
                     (state.buffs.active(Item::Boots) ? balance::kBootsSpeed : 1.0F) *
                     (state.sky.is(Weather::Wind) ? balance::kWindPace : 1.0F);
    const Vec2 next = walk(query, *walls, transform->position2D(),
                           (direction * (pace * dt)) + state.dash.take(dt), kBearerWidth, kFeet, true);
    const bool walked = teserra::math::length(next - transform->position2D()) > 0.5F * dt;
    state.stepSeconds = walked ? state.stepSeconds - dt : 0.0F;
    if (walked && state.stepSeconds <= 0.0F) {
        playSound(ctx, state, ctx.resource<const Art>().step);
        state.stepSeconds = 0.3F;
    }
    transform->setPosition2D(next);
    if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(state.player)) {
        sprite->sortDepth = -(next.y - kFeet);
    }
    if (state.autoplay) {
        checkGround(state, canStand(island, next, kBearerWidth, kFeet, -0.01F, true));
    }
}

// The camera follows the bearer and stops at the map's edges.
void followPlayer(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const Island& island = ctx.resource<const Island>();
    const teserra::UVec2 output = ctx.resource<const scene::UiScreen>().outputSize;
    const Vec2 view = viewHalf(output.x, output.y);
    const auto within = [](f32 value, f32 half, f32 size) {
        return size > 2.0F * half ? std::clamp(value, half, size - half) : size * 0.5F;
    };
    Vec2 at = playerPosition(ctx, state);
    if (state.phase == RoundPhase::Entrance) {
        // The camera glides to the chief, holds and glides back (#511).
        if (const scene::Transform* chief = ctx.tryGet<const scene::Transform>(state.lord)) {
            at = entranceCamera(at, chief->position2D(), state.entranceSeconds);
        }
    }
    if (scene::Transform* camera = ctx.tryGet<scene::Transform>(state.camera)) {
        camera->setPosition2D({within(at.x, view.x, island.size.x), within(at.y, view.y, island.size.y)});
    }
}

// What each kind of goblin is like; health grows with time (toughness).
struct EnemySpec {
    balance::EnemyStats stats;
    /// How large it draws, relative to its art.
    f32 scale;
    /// Its body: what keeps goblins apart.
    f32 radius;
    /// The width of its feet, for walking (below a cell, so every way is open to it).
    f32 width;
    /// Its collider's side.
    f32 body;

    /// How far below its position its feet are.
    [[nodiscard]] constexpr f32 feet() const noexcept { return kFeet * scale; }
};

EnemySpec specOf(EnemyKind kind) {
    switch (kind) {
        case EnemyKind::Wisp:
            return {.stats = balance::kWisp, .scale = 0.9F, .radius = 0.3F, .width = 0.55F, .body = 0.65F};
        case EnemyKind::Brute:
            return {.stats = balance::kBrute, .scale = 1.4F, .radius = 0.55F, .width = 0.8F, .body = 1.2F};
        case EnemyKind::Lord:
            return {.stats = balance::kLord,
                    .scale = balance::kChiefScale,
                    .radius = 0.9F,
                    .width = balance::kChiefWidth,
                    .body = 2.0F};
        case EnemyKind::Decoy:
            return {.stats = balance::kDecoy,
                    .scale = balance::kChiefScale,
                    .radius = 0.9F,
                    .width = balance::kChiefWidth,
                    .body = 2.0F};
        case EnemyKind::Guard:
            return {.stats = balance::kGuard, .scale = 1.1F, .radius = 0.4F, .width = 0.65F, .body = 0.85F};
        case EnemyKind::Spitter:
            return {
                .stats = balance::kSpitter, .scale = 0.95F, .radius = 0.34F, .width = 0.58F, .body = 0.75F};
        case EnemyKind::Splitter:
            return {
                .stats = balance::kSplitter, .scale = 1.25F, .radius = 0.46F, .width = 0.7F, .body = 1.0F};
        case EnemyKind::Shade:
            break;
    }
    return {.stats = balance::kShade, .scale = 1.0F, .radius = 0.36F, .width = 0.6F, .body = 0.8F};
}

const Art::Clip& enemyClip(const Art& art, EnemyKind kind, EnemyAction action, Facing facing) {
    return art.enemies[static_cast<usize>(kind)][static_cast<usize>(action)][static_cast<usize>(facing)];
}

// Whether a goblin may appear at `at`: free ground with a way to the bearer.
bool canSpawn(const Island& island, Vec2 at, const EnemySpec& spec) {
    if (!canStand(island, at, spec.width, spec.feet(), 0.02F)) {
        return false;
    }
    const scene::FlowField& field = island.way->field();
    return field.empty() ||
           field.cost(field.grid().cellAt(footing(at, spec.feet()))) != scene::FlowField::kUnreachable;
}

// Just outside the view (13.5 units high, about 24 wide) around `around`; nothing if a few tries find no
// ground there.
std::optional<Vec2> spawnPoint(GameState& state, const Island& island, Vec2 around, const EnemySpec& spec) {
    const Vec2 half = viewHalf(16, 9);
    for (int tries = 0; tries < 16; ++tries) {
        const f32 margin = 1.2F + (state.random() * 2.5F);
        const f32 along = (state.random() * 2.0F) - 1.0F;
        const f32 side = state.random() < 0.5F ? -1.0F : 1.0F;
        const Vec2 outer = half + Vec2{margin};
        const Vec2 offset = state.random() < half.x / (half.x + half.y)
                                ? Vec2{along * outer.x, side * outer.y}
                                : Vec2{side * outer.x, along * outer.y};
        if (canSpawn(island, around + offset, spec)) {
            return around + offset;
        }
    }
    return std::nullopt;
}

// Anywhere on the island but next to the bearer, for the stress run's crowd.
std::optional<Vec2> stressPoint(GameState& state, const Island& island, Vec2 around, const EnemySpec& spec) {
    for (int tries = 0; tries < 32; ++tries) {
        const Vec2 at{state.random() * island.size.x, state.random() * island.size.y};
        if (teserra::math::length(at - around) > 4.0F && canSpawn(island, at, spec)) {
            return at;
        }
    }
    return std::nullopt;
}

} // namespace

bool canSpawnKind(const Island& island, Vec2 at, EnemyKind kind) {
    return canSpawn(island, at, specOf(kind));
}

namespace {

// The shield of a shield goblin: its own sprite, drawn over the goblin and held toward the bearer. The null
// entity if there are more shield goblins than shields.
ecs::Entity addShield(ecs::SystemContext& ctx, const Art& art, ecs::Entity owner) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity shield = ctx.resource<Pools>().take(commands, Pooled::Shield);
    if (shield.isNull()) {
        return shield;
    }
    commands.set<scene::Transform>(shield, scene::Transform{.position = {0.5F, 0.0F, 0.0F}});
    commands.set<scene::SpriteRenderer>(
        shield, scene::SpriteRenderer{.texture = art.icons[static_cast<usize>(Upgrade::Shield)],
                                      .size = Vec2{0.8F},
                                      .layer = layer::kBar,
                                      .sortDepth = -1.0F});
    commands.set<scene::Parent>(shield, scene::Parent{owner});
    commands.set<GuardShield>(shield, GuardShield{.owner = owner});
    return shield;
}

// Takes a goblin from its pool and what its last life left off it.
ecs::Entity takeGoblin(ecs::SystemContext& ctx) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity goblin = ctx.resource<Pools>().take(commands, Pooled::Goblin);
    if (!goblin.isNull()) {
        commands.removeIfPresent<Poisoned>(goblin);
        commands.removeIfPresent<Burning>(goblin);
        commands.removeIfPresent<Chilled>(goblin);
        commands.removeIfPresent<Bolting>(goblin);
        removeNightLight(commands, goblin);
    }
    return goblin;
}

} // namespace

ecs::Entity spawnEnemy(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 at, EnemyKind kind,
                       f32 toughness, Elite elite) {
    const EnemySpec spec = specOf(kind);
    ecs::Commands& commands = ctx.commands();
    // A chief and its clones are few, and other things hang on them: they are made and destroyed.
    const bool single = kind == EnemyKind::Lord || kind == EnemyKind::Decoy;
    const ecs::Entity enemy = single ? commands.create() : takeGoblin(ctx);
    if (enemy.isNull()) {
        return enemy;
    }
    // The crowd keeps up with the bearer (#508). A chief has its own growth and speed, and its strength goes
    // by which one of the round it is (#483) and, past the first two, by the bearer's damage (#509).
    const bool chief = kind == EnemyKind::Lord;
    f32 health = spec.stats.health * toughness * state.boons.goblinHealth *
                 (chief ? balance::chiefHealthFactor(state.seconds)
                        : balance::healthFactor(state.level, state.seconds));
    if (kind == EnemyKind::Decoy) {
        health = spec.stats.health; // one hit
    }
    if (chief) {
        const u32 number = ++state.lords;
        health *= balance::lordStrength(number) * balance::lordGrit(number, state.damage * state.might) *
                  (state.autoplay ? balance::kDemoChiefToughness : 1.0F);
    }
    // A relic's faster goblins stay under the speed cap too.
    const f32 base = (spec.stats.speed + (state.random() * 0.4F)) * state.boons.goblinSpeed;
    f32 speed = chief ? base : balance::enemySpeed(base, state.level, state.seconds);
    // An elite is bigger, tinted, and either quick or tough (#441).
    const EliteSpec traits = eliteSpec(elite);
    health *= traits.health;
    speed *= traits.speed;
    const f32 drawn = spec.scale * (elite != Elite::None ? balance::kEliteScale : 1.0F);
    commands.set<scene::Transform>(enemy,
                                   scene::Transform{.position = {at, 0.0F}, .scale = {drawn, drawn, 1.0F}});
    commands.set<scene::SpriteRenderer>(
        enemy,
        scene::SpriteRenderer{.tint = elite != Elite::None
                                          ? Color{.r = traits.r, .g = traits.g, .b = traits.b, .a = 1.0F}
                                      : kind == EnemyKind::Guard
                                          ? Color{.r = 0.6F, .g = 0.78F, .b = 1.0F, .a = 1.0F}
                                          : (kind == EnemyKind::Decoy
                                                 ? kDecoyTint
                                                 : (kind == EnemyKind::Spitter
                                                        ? Color{.r = 0.6F, .g = 1.0F, .b = 0.5F, .a = 1.0F}
                                                    : kind == EnemyKind::Splitter
                                                        ? Color{.r = 0.85F, .g = 0.55F, .b = 1.0F, .a = 1.0F}
                                                        : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F})),
                              .layer = layer::kActor,
                              .sortDepth = -(at.y - spec.feet())});
    commands.set<scene::Collider>(enemy,
                                  scene::Collider{.size = Vec2{spec.body}, .layer = kEnemyLayer, .mask = 0});
    commands.set<Enemy>(
        enemy, Enemy{.kind = kind,
                     .health = health,
                     .maxHealth = health,
                     .speed = speed,
                     .xp = spec.stats.xp,
                     .held = kind == EnemyKind::Decoy,
                     .shield = kind == EnemyKind::Guard ? balance::kGuardHits : 0,
                     .spitIn = spitDelay(state.random()),
                     .elite = elite,
                     .serial = ++state.spawned,
                     .guardShield = kind == EnemyKind::Guard ? addShield(ctx, art, enemy) : ecs::Entity{}});
    // Each starts somewhere in its run, so a crowd does not move in step.
    commands.set<scene::SpriteAnimation>(
        enemy, scene::SpriteAnimation{.clip = enemyClip(art, kind, EnemyAction::Run, Facing::Right),
                                      .time = state.random()});
    if (state.stressEnemies > 0) {
        // Every goblin breathes: the tween system at thousands of entities.
        scene::Tween tween;
        static_cast<void>(
            tween.add(scene::TweenTrack::scale(Vec3{spec.scale, spec.scale, 1.0F},
                                               Vec3{spec.scale * 1.15F, spec.scale * 1.15F, 1.0F},
                                               0.4F + (0.4F * state.random()), teserra::Ease::SineInOut)
                          .repeating(scene::TweenMode::PingPong)));
        commands.set<scene::Tween>(enemy, tween);
    }
    ++state.enemies;
    return enemy;
}

namespace {

// The mix of the crowd by how hot the round is: torches, then TNT goblins and later barrels.
EnemyKind nextKind(GameState& state, f32 hot) {
    const f32 spitterHeat = state.autoplay ? balance::kDemoSpittersFromHeat : balance::kSpittersFromHeat;
    if (spitterJoins(hot, spitterHeat, state.random())) {
        return EnemyKind::Spitter;
    }
    const f32 splitterHeat = state.autoplay ? balance::kDemoSplittersFromHeat : balance::kSplittersFromHeat;
    if (splitterJoins(hot, splitterHeat, state.random())) {
        return EnemyKind::Splitter;
    }
    const f32 roll = state.random();
    const f32 guardHeat = state.autoplay ? balance::kDemoGuardFromHeat : balance::kGuardFromHeat;
    if (guardJoins(hot, guardHeat, roll, balance::kWispShare)) {
        return EnemyKind::Guard;
    }
    if (hot >= balance::kBrutesFromHeat && roll < balance::kBruteShare) {
        return EnemyKind::Brute;
    }
    if (hot >= balance::kWispsFromHeat && roll < balance::kWispShare) {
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
    const Island& island = ctx.resource<const Island>();
    const Vec2 around = playerPosition(ctx, state);
    if (state.stressEnemies > 0) {
        while (state.enemies < state.stressEnemies) {
            // Some are spitters, so that blobs from the crowd fly too (#441).
            const EnemyKind kind = stressSpitter(state.enemies) ? EnemyKind::Spitter : EnemyKind::Shade;
            const std::optional<Vec2> at = stressPoint(state, island, around, specOf(kind));
            if (!at || spawnEnemy(ctx, state, art, *at, kind).isNull()) {
                break;
            }
        }
        return;
    }
    // Thin at first; the crowd and how many of it live at once grow with time and the bearer's level.
    // A mine's door held draws the horde in.
    const f32 hot =
        balance::heat(state.level, state.seconds) + (state.shrineCharging ? balance::kShrineHeat : 0.0F);
    const u32 cap = std::min(balance::maxAlive(hot), kMaxEnemies);
    state.spawnBudget += balance::spawnsPerSecond(hot) * ctx.resource<const scene::Time>().deltaSeconds();
    while (state.spawnBudget >= 1.0F && state.enemies < cap) {
        state.spawnBudget -= 1.0F;
        const EnemyKind kind = nextKind(state, hot);
        if (const std::optional<Vec2> at = spawnPoint(state, island, around, specOf(kind))) {
            // Now and then a goblin of the crowd is an elite.
            const bool plain = kind == EnemyKind::Shade || kind == EnemyKind::Wisp;
            const f32 eliteHeat = state.autoplay ? balance::kDemoElitesFromHeat : balance::kElitesFromHeat;
            const Elite elite =
                plain ? eliteRoll(hot, eliteHeat, state.random(), state.random()) : Elite::None;
            spawnEnemy(ctx, state, art, *at, kind, 1.0F, elite);
        }
    }
    state.spawnBudget = std::min(state.spawnBudget, 1.0F);
    // The Goblin Chief, one at a time.
    if (balance::chiefIsDue(state.seconds, state.nextLordSeconds) && state.lord == ecs::Entity{}) {
        if (const std::optional<Vec2> at = spawnPoint(state, island, around, specOf(EnemyKind::Lord))) {
            state.lord = spawnEnemy(ctx, state, art, *at, EnemyKind::Lord);
            state.nextLordSeconds = state.seconds + balance::kLordEverySeconds;
            playSound(ctx, state, art.lordRoar);
            if (state.stressEnemies == 0) {
                // The round stands still while the camera shows it (#511); the demo skips it at once.
                state.phase = RoundPhase::Entrance;
                state.entranceSeconds = 0.0F;
                state.banner = "The Goblin Chief arrives!";
                state.bannerLeft = balance::kEntranceSeconds;
            }
            state.weatherDue = true;
            addNightLight(ctx.commands(), state.lord, 2.6F, {.r = 1.0F, .g = 0.2F, .b = 0.1F, .a = 1.0F},
                          0.8F);
            addNightShade(ctx.commands(), state.lord, art, 8.0F / specOf(EnemyKind::Lord).scale);
            state.shakeRequest += state.stressEnemies == 0 ? balance::kEntranceShake : 0.5F;
        }
    }
}

// Goblins follow the flow field around water, cliffs and trees to the bearer, move as a crowd (apart, in step
// with their neighbors), take another way where one is full, surround the bearer and attack.
void chase(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Vec2 target = playerPosition(ctx, state);
    const Vec2 targetFeet = footing(target, kFeet);
    Island& island = ctx.resource<Island>();
    const scene::Tilemap* map = mapOf(ctx, island);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    if (walls == nullptr) {
        return;
    }
    island.way->update(island.walk, targetFeet, ctx.jobs());
    const scene::FlowField& field = island.way->field();
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    const Art& art = ctx.resource<const Art>();
    // Where everyone stands and wants to go first. One view for both passes: they visit the goblins in the
    // same order.
    auto goblins = ctx.view<scene::Transform, Enemy, scene::SpriteRenderer, scene::SpriteAnimation>();
    scene::CrowdGrid& crowd = island.crowd;
    std::vector<Wish>& wishes = island.wishes;
    crowd.clear();
    wishes.clear();
    for (const auto& [entity, transform, enemy, sprite, animation] : goblins) {
        const EnemySpec spec = specOf(enemy.kind);
        const Vec2 at = transform.position2D();
        const Vec2 feet = footing(at, spec.feet());
        crowd.add({.position = feet, .radius = spec.radius, .velocity = enemy.velocity});
        const Vec2 toBearer = target - at;
        const f32 distance = teserra::math::length(toBearer);
        // A spitter stops where it can spit; the rest come close.
        const f32 stop =
            enemy.kind == EnemyKind::Spitter ? balance::kSpitRange : 0.45F + (spec.radius * 0.5F);
        // A stampede or the treasure goblin runs its own way, not to the bearer (#498).
        const Bolting* bolt = state.bolting > 0 ? ctx.tryGet<const Bolting>(entity) : nullptr;
        Wish wish{.moving = bolt != nullptr || distance > stop};
        const bool walled = distance <= kDirectRange && !island.raised.empty() &&
                            crossesCells(feet, targetFeet, island.raised, spec.width * 0.5F);
        if (bolt != nullptr) {
            wish.desired = bolt->way;
        } else if (distance > kDirectRange || (walled && wish.moving)) {
            const Vec2 flow = field.sample(feet);
            wish.desired = teserra::math::dot(flow, flow) > 0.25F ? flow : normalizedOr(toBearer, {});
        } else if (wish.moving) {
            // Close by, each heads for its own place around the bearer instead of the one spot.
            wish.desired =
                normalizedOr(scene::ringTarget(targetFeet, stop * 0.8F, entity.index()) - feet, {});
        }
        wishes.push_back(wish);
    }
    crowd.build();
    // Steering only reads the grid, so it runs on the workers.
    const auto steer = [&](usize first, usize last) {
        for (usize i = first; i < last; ++i) {
            Wish& wish = wishes[i];
            const auto index = static_cast<u32>(i);
            if (wish.moving) {
                wish.heading = crowd.steer(index, wish.desired, kSteering);
            }
            wish.push = crowd.separation(index, kNeighbors);
        }
    };
    if (teserra::JobSystem* jobs = ctx.jobs()) {
        jobs->parallelFor(0, wishes.size(), 128, steer);
    } else {
        steer(0, wishes.size());
    }
    // Cells the crowd fills cost the flow field more from now on, so those behind go round.
    island.congestionSeconds -= dt;
    if (island.congestionSeconds <= 0.0F) {
        island.congestionSeconds = kCongestionEvery;
        crowd.applyCongestion(island.walk, kCongestion);
    }
    usize index = 0;
    for (auto [entity, transform, enemy, sprite, animation] : goblins) {
        const EnemySpec spec = specOf(enemy.kind);
        Vec2 at = transform.position2D();
        const Wish& wish = wishes[index++];
        if (!island.raised.empty()) {
            // A piece of the wall rose where it stands: out of it, whatever it was doing.
            const Vec2 out = pushedOut(query, *walls, at, spec.width, spec.feet());
            if (out != at) {
                at = out;
                transform.setPosition2D(at);
                sprite.sortDepth = -(at.y - spec.feet());
            }
        }
        if (enemy.held) {
            continue; // a chief in a move of its own
        }
        const Bolting* bolt = state.bolting > 0 ? ctx.tryGet<const Bolting>(entity) : nullptr;
        const f32 own =
            bolt != nullptr ? boltingSpeed(enemy.speed, bolt->speed, bolt->treasure) : enemy.speed;
        const Vec2 wanted = wish.heading * (own * enemy.pace * trialPace(state.trial));
        enemy.velocity += (wanted - enemy.velocity) * std::min(1.0F, kTurnRate * dt);
        if (enemy.pace == 0.0F) {
            enemy.velocity = {};
        }
        Vec2 step = enemy.velocity * dt;
        const f32 pushed = teserra::math::length(wish.push);
        const f32 most = kPushSpeed * dt;
        step += pushed > most ? wish.push * (most / pushed) : wish.push;
        step += enemy.knock * dt;
        enemy.knock *= std::max(0.0F, 1.0F - (kKnockDecay * dt));
        const Vec2 next = walk(query, *walls, at, step, spec.width, spec.feet());
        transform.setPosition2D(next);
        sprite.sortDepth = -(next.y - spec.feet());
        if (state.autoplay) {
            checkGround(state, canStand(island, next, spec.width, spec.feet(), -0.01F));
        }
        if (enemy.pace == 0.0F) {
            continue; // frozen: it stands as it was
        }
        // It looks where it goes, and swings once it is there.
        const Vec2 toBearer = target - next;
        const f32 distance = teserra::math::length(toBearer);
        const f32 look = distance < kDirectRange ? toBearer.x : enemy.velocity.x;
        if (std::abs(look) > 0.2F) {
            enemy.facing = look < 0.0F ? Facing::Left : Facing::Right;
        }
        enemy.action = distance < 0.75F + (spec.radius * 0.5F) ? EnemyAction::Attack : EnemyAction::Run;
        const Art::Clip& clip = enemyClip(art, enemy.kind, enemy.action, enemy.facing);
        if (animation.clip != clip) {
            animation.clip = clip;
        }
    }
}

// The way from `from` to the nearest goblin in range of an arrow.
std::optional<Vec2> nearestGoblin(ecs::SystemContext& ctx, Vec2 from) {
    std::vector<ecs::Entity> inRange;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), from, kAimRange, kEnemyLayer, inRange);
    std::optional<Vec2> nearest;
    f32 best = kAimRange * kAimRange;
    for (const ecs::Entity entity : inRange) {
        const Enemy* enemy = ctx.tryGet<const Enemy>(entity);
        const scene::Transform* transform = ctx.tryGet<const scene::Transform>(entity);
        if (enemy != nullptr && transform != nullptr && enemy->health > 0.0F) {
            const Vec2 offset = transform->position2D() - from;
            const f32 distance = teserra::math::dot(offset, offset);
            if (distance < best) {
                best = distance;
                nearest = offset;
            }
        }
    }
    return nearest;
}

// A volley of the bearer's arrows from `from` toward the angle `aim`, each doing `damage`.
void loose(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 from, f32 aim, f32 damage) {
    ecs::Commands& commands = ctx.commands();
    // Arrows take the colors of the elements the bearer has, in turn.
    std::array<Color, 4> tints{};
    u32 elements = 0;
    for (const auto& [upgrade, color] : {std::pair{Upgrade::Venom, kVenomColor},
                                         {Upgrade::Frost, kFrostColor},
                                         {Upgrade::Blaze, kBlazeColor},
                                         {Upgrade::Storm, kStormColor}}) {
        if (state.taken(upgrade) > 0) {
            tints[elements++] = color;
        }
    }
    for (u32 i = 0; i < state.bolts; ++i) {
        // Extra bolts fan out around the aim.
        const f32 angle = aim + ((static_cast<f32>(i) - (static_cast<f32>(state.bolts - 1) * 0.5F)) * 0.18F);
        const ecs::Entity bolt = ctx.resource<Pools>().take(commands, Pooled::Arrow);
        scene::Transform transform{.position = {from, 0.0F}};
        transform.setRotation2D(angle);
        commands.set<scene::Transform>(bolt, transform);
        commands.set<scene::SpriteRenderer>(
            bolt,
            scene::SpriteRenderer{.texture = art.arrow.texture,
                                  .uv = art.arrow.uv,
                                  .size = art.arrow.size,
                                  .tint = elements > 0 ? tints[(i + state.shotSerial) % elements]
                                                       : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                                  .layer = layer::kShot});
        // A small light flies with it, of its element's color.
        addNightLight(commands, bolt, 1.2F,
                      elements > 0 ? tints[(i + state.shotSerial) % elements]
                                   : Color{.r = 1.0F, .g = 0.82F, .b = 0.55F, .a = 1.0F},
                      0.55F);
        const u32 ricochet = state.taken(Upgrade::Ricochet);
        commands.set<Bolt>(bolt, Bolt{.velocity = Vec2{std::cos(angle), std::sin(angle)} * kBoltSpeed,
                                      .life = balance::arrowSeconds(ricochet) *
                                              (state.sky.is(Weather::Night) ? balance::kNightArrows : 1.0F),
                                      .damage = damage,
                                      .pierce = state.pierce,
                                      .bounces = balance::bounces(ricochet)});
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
    const Vec2 from = playerPosition(ctx, state);
    const std::optional<Vec2> nearest = nearestGoblin(ctx, from);
    if (!nearest) {
        state.fireTimer = 0.0F; // fire as soon as something comes in range
        return;
    }
    state.fireTimer = state.fireInterval *
                      (state.buffs.active(Item::Quiver) ? balance::kQuiverInterval : 1.0F) *
                      (state.streak.frenzied() ? balance::kFrenzyInterval : 1.0F);
    const Art& art = ctx.resource<const Art>();
    const f32 aim = std::atan2(nearest->y, nearest->x);
    // The archer's clip for this direction, from straight up (0) to straight down (4).
    const f32 elevation = std::atan2(nearest->y, std::abs(nearest->x));
    state.shot = static_cast<u32>(std::clamp(2.0F - std::round(elevation / 0.7853982F), 0.0F, 4.0F));
    state.shootSeconds = kShootSeconds;
    ++state.shotSerial;
    if (!state.moving) {
        state.facing = nearest->x < 0.0F ? Facing::Left : Facing::Right;
    }
    loose(ctx, state, art, from, aim, state.damage);
    // The clones loose the same volley, weaker, each at the goblin nearest to it (#487).
    for (const auto& [entity, transform, clone] : ctx.view<const scene::Transform, const Clone>()) {
        const Vec2 at = transform.position2D();
        if (const std::optional<Vec2> theirs = nearestGoblin(ctx, at)) {
            loose(ctx, state, art, at, std::atan2(theirs->y, theirs->x),
                  state.damage * balance::kCloneDamage);
        }
    }
    playSound(ctx, state, art.shoot);
}

void spawnNumber(ecs::SystemContext& ctx, GameState& state, Vec2 at, f32 damage, Color color,
                 u32 most = kMaxFloating) {
    if (state.floating >= most) {
        return;
    }
    ++state.floating;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity number = ctx.resource<Pools>().take(commands, Pooled::Number);
    commands.set<scene::Transform>(number, scene::Transform{.position = {at + Vec2{0.0F, 0.4F}, 0.0F}});
    commands.set<scene::Text>(number, scene::Text{.text = std::format("{:.0f}", damage),
                                                  .size = 0.45F,
                                                  .color = color,
                                                  .align = scene::TextAlign::Center,
                                                  .pivot = {0.5F, 0.0F},
                                                  .layer = layer::kNumber,
                                                  .emissive = true});
    commands.set<Floating>(number);
    // A pop out of the hit, then a drift upward that slows.
    const Vec3 from{at + Vec2{0.0F, 0.4F}, 0.0F};
    scene::Tween tween;
    static_cast<void>(tween.add(
        scene::TweenTrack::scale(Vec3{1.9F, 1.9F, 1.0F}, Vec3{1.0F}, 0.18F, teserra::Ease::BackOut)));
    static_cast<void>(tween.add(
        scene::TweenTrack::position(from, from + Vec3{0.0F, 1.1F, 0.0F}, 0.6F, teserra::Ease::ExpoOut)));
    commands.set<scene::Tween>(number, tween);
}

// A thin health bar over an enemy, children of it so they follow and scale with it; removeEnemy() takes them
// off.
void addHealthBar(ecs::SystemContext& ctx, const Art& art, ecs::Entity owner, Enemy& enemy) {
    ecs::Commands& commands = ctx.commands();
    Pools& pools = ctx.resource<Pools>();
    if (pools.full(Pooled::BarBack) || pools.full(Pooled::BarFill)) {
        return;
    }
    constexpr f32 kWidth = 0.8F;
    const Vec3 above{0.0F, 0.8F, 0.0F};
    const ecs::Entity back = pools.take(commands, Pooled::BarBack);
    enemy.barBack = back;
    commands.set<scene::Transform>(back, scene::Transform{.position = above});
    commands.set<scene::SpriteRenderer>(
        back, scene::SpriteRenderer{.texture = art.white,
                                    .size = Vec2{kWidth + 0.06F, 0.14F},
                                    .tint = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.8F},
                                    .layer = layer::kBar});
    commands.set<scene::Parent>(back, scene::Parent{owner});
    const ecs::Entity fill = pools.take(commands, Pooled::BarFill);
    enemy.barFill = fill;
    commands.set<scene::Transform>(fill,
                                   scene::Transform{.position = above - Vec3{kWidth * 0.5F, 0.0F, 0.0F}});
    commands.set<scene::SpriteRenderer>(
        fill, scene::SpriteRenderer{.texture = art.white,
                                    .size = Vec2{kWidth, 0.08F},
                                    .pivot = {0.0F, 0.5F},
                                    .tint = {.r = 0.9F, .g = 0.12F, .b = 0.1F, .a = 1.0F},
                                    .layer = layer::kBar,
                                    .sortDepth = 1.0F});
    commands.set<scene::Parent>(fill, scene::Parent{owner});
    commands.set<EnemyBar>(fill, EnemyBar{.owner = owner});
}

} // namespace

// A one-shot effect at `at`, gone when its clip ends.
void spawnRemains(ecs::SystemContext& ctx, GameState& state, const Art::Clip& clip, Vec2 at, f32 scale,
                  teserra::i16 on) {
    if (state.remains >= kMaxRemains) {
        return;
    }
    ++state.remains;
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity remains = ctx.resource<Pools>().take(commands, Pooled::Remains);
    commands.set<scene::Transform>(remains,
                                   scene::Transform{.position = {at, 0.0F}, .scale = {scale, scale, 1.0F}});
    // Blasts light themselves, even at night.
    commands.set<scene::SpriteRenderer>(
        remains, scene::SpriteRenderer{
                     .emissive = on == layer::kBurst, .layer = on, .sortDepth = -(at.y - (kFeet * scale))});
    commands.set<scene::SpriteAnimation>(remains, scene::SpriteAnimation{.clip = clip});
    commands.set<Remains>(remains);
    if (on == layer::kBurst) {
        // The blast lights the island for a moment.
        addNightLight(commands, remains, 3.2F, {.r = 1.0F, .g = 0.62F, .b = 0.2F, .a = 1.0F}, 1.4F, 2.4F);
    } else {
        removeNightLight(commands, remains);
    }
}

std::optional<Vec2> cursorOnGround(ecs::SystemContext& ctx, const GameState& state) {
    const auto& screen = ctx.resource<const scene::UiScreen>();
    const auto& pointer = ctx.resource<const scene::UiPointer>();
    const Vec2 size = scene::uiScreenSize(ctx.resource<const scene::UiSettings>(), screen.outputSize);
    const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
    if (size.y <= 0.0F || camera == nullptr) {
        return std::nullopt;
    }
    return camera->position2D() + ((pointer.position - (size * 0.5F)) * (kViewHeight / size.y));
}

void checkGround(GameState& state, bool free) {
    state.inWalls += free ? 0U : 1U;
    TESERRA_ASSERT(free, "something ended a frame inside a wall");
}

void puffAt(GameState& state, Vec2 at) {
    if (state.puffCount < state.puffs.size()) {
        state.puffs[state.puffCount++] = at;
    }
}

void hurtBearer(ecs::SystemContext& ctx, GameState& state, f32 damage) {
    if (state.phase != RoundPhase::Playing || state.hurtCooldown > 0.0F || state.dash.safe > 0.0F ||
        state.stressEnemies > 0) {
        return;
    }
    // A shield takes the hit, the demo's too, and breaks; the usual moment of safety follows (#518).
    const u32 shield = state.taken(Upgrade::Shield);
    if (shield > 0 && state.shieldWait <= 0.0F) {
        state.shieldWait = balance::shieldRecharge(shield);
        state.hurtCooldown = balance::kHurtCooldown;
        const Vec2 at = playerPosition(ctx, state);
        for (int i = 0; i < 8; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 8.0F;
            puffAt(state, at + (Vec2{std::cos(angle), std::sin(angle) * 0.8F} * 0.9F));
        }
        playSound(ctx, state, ctx.resource<const Art>().blast, 0.5F, 1.6F);
        state.shakeRequest += 0.25F;
        return;
    }
    if (state.autoplay) {
        return;
    }
    state.health -= damage;
    state.hurtCooldown = balance::kHurtCooldown;
    playSound(ctx, state, ctx.resource<const Art>().hurt);
    state.shakeRequest += 0.45F;
    if (state.health <= 0.0F) {
        state.health = 0.0F;
        state.phase = RoundPhase::GameOver;
        state.bestSeconds = std::max(state.bestSeconds, state.seconds);
        state.bestKills = std::max(state.bestKills, state.kills);
    }
}

void playSound(ecs::SystemContext& ctx, GameState& state, const Art::Cue& cue, f32 volume, f32 pitch) {
    const auto* audio = ctx.tryResource<const teserra::audio::Audio>();
    if (audio == nullptr || audio->engine == nullptr || cue.count == 0) {
        return;
    }
    // The mixer keeps a crowd of the same sound apart: so many at once, so soon again, the less important
    // giving way.
    const f32 tone = cue.tones ? toneOf(state.soundCount) : 1.0F;
    const Art::Sound& clip = cue.variants[state.soundCount++ % cue.count];
    if (clip.isLoaded()) {
        (void)audio->engine->play(clip.get(), {.volume = cue.volume * volume,
                                               .pitch = safePitch(pitch * tone, cue.pitch),
                                               .priority = cue.priority,
                                               .maxInstances = cue.most,
                                               .minInterval = cue.interval,
                                               .pitchVariation = cue.pitch,
                                               .volumeVariation = cue.pitch});
    }
}

namespace {

// The goblin as it stood, falling apart over its skull.
void spawnHusk(ecs::SystemContext& ctx, GameState& state, const Art& art, const Enemy& enemy, Vec2 at) {
    if (state.husks >= kMaxHusks) {
        return;
    }
    ++state.husks;
    const EnemySpec& spec = specOf(enemy.kind);
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity husk = ctx.resource<Pools>().take(commands, Pooled::Husk);
    commands.set<scene::Transform>(
        husk, scene::Transform{.position = {at, 0.0F}, .scale = {spec.scale, spec.scale, 1.0F}});
    commands.set<scene::SpriteRenderer>(husk,
                                        scene::SpriteRenderer{.material = art.crumble,
                                                              .layer = layer::kActor,
                                                              .sortDepth = -(at.y - spec.feet()) + 0.01F});
    commands.set<scene::SpriteAnimation>(
        husk, scene::SpriteAnimation{.clip = enemyClip(art, enemy.kind, enemy.action, enemy.facing),
                                     .playing = false});
    commands.set<Remains>(husk, Remains{.husk = true});
}

} // namespace

namespace {

// A shield takes an arrow: a clang and a puff, and a break with a burst of puffs when it was the last it
// could.
void blockWithShield(ecs::SystemContext& ctx, GameState& state, const Art& art, Enemy& enemy, Vec2 where) {
    enemy.shield = shieldAfterHit(enemy.shield);
    enemy.blocked = true;
    puffAt(state, where);
    if (enemy.shield > 0) {
        playSound(ctx, state, art.blast, 0.2F, 1.9F);
        return;
    }
    for (int i = 0; i < 6; ++i) {
        const f32 angle = 6.2831853F * static_cast<f32>(i) / 6.0F;
        puffAt(state, where + (Vec2{std::cos(angle), std::sin(angle) * 0.8F} * 0.6F));
    }
    playSound(ctx, state, art.blast, 0.45F, 1.3F);
    state.shakeRequest += 0.1F;
}

} // namespace

void vanishDecoy(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity decoy, Enemy& enemy,
                 Vec2 where) {
    if (enemy.health <= 0.0F) {
        return; // gone already this frame
    }
    enemy.health = 0.0F;
    for (int i = 0; i < 8; ++i) {
        const f32 angle = 6.2831853F * static_cast<f32>(i) / 8.0F;
        puffAt(state, where + (Vec2{std::cos(angle), std::sin(angle) * 0.8F} * 0.8F));
    }
    playSound(ctx, state, art.death, 0.4F, 1.5F);
    ctx.commands().destroy(decoy);
    --state.enemies;
}

void removeEnemy(ecs::SystemContext& ctx, ecs::Entity entity, Enemy& enemy) {
    ecs::Commands& commands = ctx.commands();
    Pools& pools = ctx.resource<Pools>();
    const auto drop = [&](Pooled kind, ecs::Entity& part) {
        if (!part.isNull()) {
            pools.give(commands, kind, part);
            part = {};
        }
    };
    drop(Pooled::Shield, enemy.guardShield);
    drop(Pooled::BarBack, enemy.barBack);
    drop(Pooled::BarFill, enemy.barFill);
    if (pools.owns(Pooled::Goblin, entity)) {
        pools.give(commands, Pooled::Goblin, entity);
    } else {
        commands.destroy(entity);
    }
}

void damageEnemy(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity target, Enemy& enemy,
                 const Blow& blow) {
    if (enemy.buried) {
        return; // under the ground
    }
    if (enemy.health <= 0.0F) {
        return; // killed already this frame: it goes when the commands are applied, and counts once
    }
    if (enemy.kind == EnemyKind::Decoy) {
        // Any hit undoes a clone.
        if (cloneVanishes(blow.damage)) {
            const scene::Transform* at = ctx.tryGet<const scene::Transform>(target);
            vanishDecoy(ctx, state, art, target, enemy, at != nullptr ? at->position2D() : Vec2{});
        }
        return;
    }
    if (blow.arrow && enemy.shield > 0) {
        // The shield faces the bearer: an arrow that comes at it is taken and wears it down (#517).
        const scene::Transform* at = ctx.tryGet<const scene::Transform>(target);
        const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
        if (at != nullptr && bearer != nullptr &&
            shieldBlocks(bearer->position2D() - at->position2D(), blow.away)) {
            blockWithShield(ctx, state, art, enemy, at->position2D());
            return;
        }
    }
    const f32 damage = blow.damage * state.might *
                       (state.buffs.active(Item::Bracelet) ? balance::kBraceletDamage : 1.0F) *
                       (enemy.kind == EnemyKind::Lord ? state.boons.chiefDamage : state.boons.damage);
    state.healBank += std::min(damage, std::max(enemy.health, 0.0F)) * state.leech;
    enemy.health -= damage;
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(target);
    const Vec2 where = transform != nullptr ? transform->position2D() : Vec2{};
    // Ticks leave half of the numbers to the weapons' hits.
    spawnNumber(ctx, state, where, damage, blow.number, blow.direct ? kMaxFloating : kMaxFloating / 2);
    if (blow.direct) {
        enemy.flash = kHitFlashSeconds;
        if (enemy.kind != EnemyKind::Lord) {
            const f32 push = enemy.kind == EnemyKind::Brute ? kKnockBrute : kKnockShade;
            enemy.knock = normalizedOr(blow.away, {}) * (push * state.knockback);
        }
    }
    if (enemy.health > 0.0F) {
        // Only the barrels outlast a few arrows; a bar over every goblin would double the entities of a
        // horde.
        if (!enemy.bar && enemy.kind == EnemyKind::Brute) {
            enemy.bar = true;
            addHealthBar(ctx, art, target, enemy);
        }
        return;
    }
    const f32 size = specOf(enemy.kind).scale;
    if (enemy.kind == EnemyKind::Brute) {
        state.hitStopRequest = std::max(state.hitStopRequest, 0.04F);
        spawnRemains(ctx, state, art.boom, where, 0.8F, layer::kBurst); // the powder in the barrel
        addRipple(state.ripples, where, balance::kBruteRipple);
        playSound(ctx, state, art.blast, 0.6F);
    } else if (enemy.kind == EnemyKind::Lord) {
        // A bigger blast than any other goblin's (#512): two booms, a ring of dust, a deep hit under it.
        state.hitStopRequest = std::max(state.hitStopRequest, 0.3F);
        state.shakeRequest += 1.0F;
        spawnRemains(ctx, state, art.boom, where, 2.8F, layer::kBurst);
        spawnRemains(ctx, state, art.boom, where + Vec2{0.9F, 0.5F}, 1.6F, layer::kBurst);
        addRipple(state.ripples, where, balance::kChiefRipple);
        for (int i = 0; i < 16; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 16.0F;
            puffAt(state, where + (Vec2{std::cos(angle), std::sin(angle) * 0.8F} * 2.2F));
        }
        playSound(ctx, state, art.blast);
        playSound(ctx, state, art.epicBass, 0.7F);
    }
    spawnHusk(ctx, state, art, enemy, where);
    spawnRemains(ctx, state, art.skull, where, size, layer::kActor);
    playSound(ctx, state, art.death);
    removeEnemy(ctx, target, enemy);
    --state.enemies;
    ++state.kills;
    if (blow.source) {
        ++state.weaponKills[static_cast<teserra::usize>(*blow.source)];
    }
    if (enemy.kind == EnemyKind::Lord) {
        ++state.lordsBanished;
    }
    puffAt(state, where);
    // A long streak: faster arrows and richer gold for a while (#500). A stress run measures the same work as
    // ever, so it counts none.
    if (state.stressEnemies == 0 && countKill(state.streak)) {
        state.banner = "Frenzy!";
        state.bannerLeft = 2.0F;
        state.shakeRequest += 0.5F;
        playSound(ctx, state, art.rareOffer, 1.0F, 1.25F);
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: frenzy after {} in a row at {:.0f} s",
                             state.streak.kills, state.seconds);
        }
    }
    if (!blow.blast && state.taken(Upgrade::Bomb) > 0 && state.blastCount < state.blasts.size()) {
        state.blasts[state.blastCount++] = where;
    }
    const Island& island = ctx.resource<const Island>();
    // Where it stood: its feet are on free ground, which the middle of its sprite may not be.
    const Vec2 stood = footing(where, specOf(enemy.kind).feet());
    const auto leave = [&](Vec2 at, u32 xp) {
        // Never in the water or behind a wall, where it could not be seen to be got.
        dropGold(ctx, state, art, canStand(island, at, kGoldWidth, kGoldFeet, 0.02F) ? at : stood,
                 state.streak.frenzied() ? xp * balance::kFrenzyGold : xp);
    };
    if (enemy.kind == EnemyKind::Lord) {
        // A burst of 24 big bags in a ring.
        for (u32 i = 0; i < 24; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 24.0F;
            leave(stood +
                      (Vec2{std::cos(angle), std::sin(angle)} * (1.0F + (0.6F * static_cast<f32>(i % 3)))),
                  5);
        }
        state.lord = {};
        state.lordFell = true;
        state.lordFellAt = where;
        dropLoot(ctx, state, art, enemy.kind, stood);
        return;
    }
    leave(stood, enemy.xp);
    if (enemy.elite != Elite::None) {
        spawnChest(ctx, art, stood, false); // an elite's chest
    }
    if (enemy.kind == EnemyKind::Splitter) {
        // It bursts into small goblins round where it fell, each on free ground (#441).
        // A goblin's place is the middle of its sprite, and a small one's feet sit higher in it, so the
        // pieces start lifted by the difference to land where the splitter stood.
        const f32 turn = state.random();
        const EnemySpec small = specOf(EnemyKind::Wisp);
        const Vec2 home = where + Vec2{0.0F, small.feet() - specOf(enemy.kind).feet()};
        for (u32 piece = 0; piece < balance::kSplitPieces; ++piece) {
            const SplitStep step = splitStep(piece, balance::kSplitPieces, turn);
            const Vec2 ring = home + Vec2{step.x, step.y};
            const Vec2 at = canSpawn(island, ring, small) ? ring : home;
            if (canSpawn(island, at, small)) {
                spawnEnemy(ctx, state, art, at, EnemyKind::Wisp, balance::kSplitToughness);
            }
        }
    }
    if (target == state.treasure) {
        // The treasure goblin's hoard: bags all round and a chest (#498).
        for (u32 i = 0; i < balance::kHoardBags; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / static_cast<f32>(balance::kHoardBags);
            leave(stood +
                      (Vec2{std::cos(angle), std::sin(angle)} * (1.0F + (0.7F * static_cast<f32>(i % 2)))),
                  balance::kHoardXp);
        }
        spawnChest(ctx, art, stood, false);
        state.treasure = {};
        state.banner = "The hoard is yours!";
        state.bannerLeft = 2.5F;
        state.shakeRequest += 0.4F;
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App,
                             "Lantern Rush omen: the treasure goblin falls at {:.0f} s", state.seconds);
        }
        return;
    }
    dropLoot(ctx, state, art, enemy.kind, stood);
}

namespace {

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
    std::vector<ecs::Entity> others;
    ArrowHits& arrows = ctx.resource<ArrowHits>();
    Pools& pools = ctx.resource<Pools>();
    // The view the arrows fly in: arrows that leave it by a margin are removed (#482).
    const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
    const Vec2 viewCenter = camera != nullptr ? camera->position2D() : Vec2{};
    const teserra::UVec2 output = ctx.resource<const scene::UiScreen>().outputSize;
    const Vec2 half = viewHalf(output.x, output.y);
    bool hit = false;
    for (auto [entity, transform, bolt] : ctx.view<scene::Transform, Bolt>()) {
        const Vec2 at = transform.position2D() + (bolt.velocity * dt);
        transform.setPosition2D(at);
        bolt.life -= dt;
        // Arrows fly over whatever stands: any goblin can be shot. One past the view's margin is spent
        // before it can hit anything.
        bool spent = bolt.life <= 0.0F ||
                     (camera != nullptr &&
                      balance::arrowOutOfView(at.x - viewCenter.x, at.y - viewCenter.y, half.x, half.y));
        touched.clear();
        scene::queryRadius(grid, at, 0.4F, kEnemyLayer, touched);
        for (const ecs::Entity target : touched) {
            Enemy* enemy = ctx.tryGet<Enemy>(target);
            if (spent || enemy == nullptr || enemy->health <= 0.0F || bolt.went(*enemy)) {
                continue; // dead already this frame, or a goblin this arrow went through
            }
            damageEnemy(
                ctx, state, art, target, *enemy,
                {.damage = bolt.damage, .away = bolt.velocity, .arrow = true, .source = Upgrade::Damage});
            if (enemy->blocked) {
                // The shield took it: spent, with no pierce, no bounce and no element (#517).
                enemy->blocked = false;
                bolt.remember(*enemy);
                spent = true;
                continue;
            }
            arrows.struck.push_back({.enemy = target, .damage = bolt.damage});
            bolt.remember(*enemy);
            hit = true;
            if (bolt.pierce > 0) {
                --bolt.pierce;
                continue;
            }
            // Spent, unless it bounces on to the nearest goblin it has not been through.
            spent = true;
            if (bolt.bounces == 0) {
                continue;
            }
            others.clear();
            scene::queryRadius(grid, at, balance::kBounceRange, kEnemyLayer, others);
            f32 best = balance::kBounceRange * balance::kBounceRange * 2.0F;
            Vec2 toward{};
            for (const ecs::Entity other : others) {
                const Enemy* next = ctx.tryGet<const Enemy>(other);
                const scene::Transform* where = ctx.tryGet<const scene::Transform>(other);
                if (next == nullptr || where == nullptr || next->health <= 0.0F || bolt.went(*next)) {
                    continue;
                }
                const Vec2 offset = where->position2D() - at;
                const f32 distance = teserra::math::dot(offset, offset);
                if (distance < best && distance > 0.0F) {
                    best = distance;
                    toward = offset;
                }
            }
            if (toward != Vec2{}) {
                --bolt.bounces;
                bolt.velocity = teserra::math::normalize(toward) * kBoltSpeed;
                bolt.life = std::max(bolt.life, 0.5F);
                transform.setRotation2D(std::atan2(toward.y, toward.x));
                spent = false;
                break; // its way has changed
            }
        }
        if (spent) {
            pools.give(commands, Pooled::Arrow, entity);
        }
    }
    if (hit) {
        playSound(ctx, state, art.hit);
    }
}

// Fire spirits circle the bearer and burn the goblins they touch, each at most once per burn interval.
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
            damageEnemy(ctx, state, art, target, *enemy,
                        {.damage = state.emberDamage,
                         .away = burnt != nullptr ? burnt->position2D() - center : Vec2{},
                         .source = Upgrade::Embers});
            hit = true;
        }
    }
    if (hit) {
        playSound(ctx, state, art.hit, 0.6F);
    }
}

// Every few seconds a shockwave expands from the bearer and strikes each goblin it sweeps over, once.
void pulse(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Art& art = ctx.resource<const Art>();
    ecs::Commands& commands = ctx.commands();
    Pools& pools = ctx.resource<Pools>();
    if (state.pulseLevel > 0) {
        state.pulseTimer -= dt;
        if (state.pulseTimer <= 0.0F) {
            state.pulseTimer = balance::pulseInterval(state.pulseLevel);
            const auto ringAt = [&](Vec2 center, f32 damage) {
                const ecs::Entity ring = pools.take(commands, Pooled::Ring);
                commands.set<scene::Transform>(ring, scene::Transform{.position = {center, 0.0F}});
                commands.set<scene::SpriteRenderer>(
                    ring, scene::SpriteRenderer{.texture = art.ring,
                                                .size = Vec2{0.1F},
                                                .tint = {.r = 1.0F, .g = 0.96F, .b = 0.8F, .a = 0.9F},
                                                .layer = layer::kRing});
                commands.set<Pulse>(
                    ring, Pulse{.maxRadius = balance::pulseRadius(state.pulseLevel), .damage = damage});
                addNightLight(commands, ring, 0.6F, {.r = 1.0F, .g = 0.93F, .b = 0.7F, .a = 1.0F}, 0.7F,
                              1.0F);
            };
            ringAt(playerPosition(ctx, state), balance::pulseDamage(state.pulseLevel));
            for (const auto& [entity, transform, clone] : ctx.view<const scene::Transform, const Clone>()) {
                ringAt(transform.position2D(),
                       balance::pulseDamage(state.pulseLevel) * balance::kCloneDamage);
            }
            playSound(ctx, state, art.pulse);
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
        if (scene::PointLight2D* light = ctx.tryGet<scene::PointLight2D>(entity)) {
            light->radius = ring.radius + 0.6F;
        }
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
            damageEnemy(ctx, state, art, target, *enemy,
                        {.damage = ring.damage, .away = at->position2D() - center, .source = Upgrade::Pulse});
        }
        if (ring.radius >= ring.maxRadius) {
            pools.give(commands, Pooled::Ring, entity);
        }
    }
}

void hurtPlayer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.hurtCooldown > 0.0F || state.dash.safe > 0.0F) {
        return;
    }
    std::vector<ecs::Entity> touching;
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), playerPosition(ctx, state), 0.5F,
                       kEnemyLayer, touching);
    // A chief's clone hurts nobody (#516), and neither does one that has fallen.
    std::erase_if(touching, [&](ecs::Entity each) {
        const Enemy* enemy = ctx.tryGet<const Enemy>(each);
        return enemy == nullptr || enemy->health <= 0.0F || enemy->kind == EnemyKind::Decoy;
    });
    if (!touching.empty()) {
        hurtBearer(ctx, state,
                   balance::contactDamage(static_cast<u32>(touching.size()), state.seconds, state.level) *
                       trialHit(state.trial));
    }
}

// Hands this frame's banish spots to the puff emitters, one each, round the pool: an emitter moves there and
// bursts; its particles live in the world, so the puffs it made before stay where they were.
void pointAway(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
    const teserra::UVec2 output = ctx.resource<const scene::UiScreen>().outputSize;
    const Vec2 center = camera != nullptr ? camera->position2D() : Vec2{};
    const Vec2 half = viewHalf(output.x, output.y);
    // What to point at: a treasure goblin getting away, then the chief and its chests.
    std::array<std::pair<Vec2, Color>, kMarkers> targets{};
    usize count = 0;
    const auto point = [&](Vec2 at, Color color) {
        const bool hidden = outOfView(at, center, half, 0.3F);
        if (hidden && count < targets.size()) {
            targets[count++] = {at, color};
        }
    };
    if (state.phase == RoundPhase::Playing && camera != nullptr) {
        if (!state.treasure.isNull() && ctx.tryGet<const Enemy>(state.treasure) != nullptr) {
            if (const scene::Transform* runner = ctx.tryGet<const scene::Transform>(state.treasure)) {
                point(runner->position2D(), kTreasureMarker);
            }
        }
        if (state.lord != ecs::Entity{} && ctx.tryGet<const Enemy>(state.lord) != nullptr) {
            if (const scene::Transform* lord = ctx.tryGet<const scene::Transform>(state.lord)) {
                point(lord->position2D(), kBossMarker);
            }
        }
        for (const bool boss : {true, false}) {
            for (const auto& [entity, transform, chest] : ctx.view<const scene::Transform, const Chest>()) {
                if (chest.boss == boss) {
                    point(transform.position2D(), boss ? kBossMarker : kChestMarker);
                }
            }
        }
        // And the nearest rune that can answer (#494), if there is a marker left for it.
        std::optional<Vec2> rune;
        for (const auto& [entity, each] : ctx.view<const Rune>()) {
            if (each.rest <= 0.0F && (!rune || teserra::math::length(each.spot - center) <
                                                   teserra::math::length(*rune - center))) {
                rune = each.spot;
            }
        }
        if (rune) {
            point(*rune, kRuneMarker);
        }
    }
    // They breathe a little, to be noticed.
    const f32 breath = 1.0F + (0.12F * std::sin(state.seconds * 6.0F));
    for (auto [entity, transform, sprite, marker] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const Marker>()) {
        sprite.visible = marker.index < count;
        if (!sprite.visible) {
            continue;
        }
        const auto [at, color] = targets[marker.index];
        const Vec2 away = at - center;
        // Inside the screen, clear of the clock and the chief's bar above and the weapons below.
        const Vec2 edge{half.x - 0.8F, half.y - (away.y > 0.0F ? 2.9F : 1.7F)};
        const f32 reach = std::min(edge.x / std::max(std::abs(away.x), 1.0e-4F),
                                   edge.y / std::max(std::abs(away.y), 1.0e-4F));
        transform.setPosition2D(center + (away * reach));
        transform.setRotation2D(std::atan2(away.y, away.x));
        transform.scale = {breath, breath, 1.0F};
        sprite.tint = color;
    }
}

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

// The fog shows while it is switched on, and leaves fall only from the trees the camera can see.
void weather(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    for (auto [entity, sprite, fog] : ctx.view<scene::SpriteRenderer, const Fog>()) {
        sprite.visible = state.fog;
    }
    const scene::Transform* camera = ctx.tryGet<const scene::Transform>(state.camera);
    const Vec2 center = camera != nullptr ? camera->position2D() : Vec2{};
    for (auto [entity, transform, emitter, leaves] :
         ctx.view<const scene::Transform, scene::ParticleEmitter, const Leaves>()) {
        const Vec2 offset = transform.position2D() - center;
        emitter.rate = std::abs(offset.x) < 14.0F && std::abs(offset.y) < 9.0F ? 0.9F : 0.0F;
    }
}

// The epic flash: a veil of light across the view that fades out, over the world and under the text.
void screenFlash(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    state.flashSeconds =
        std::max(0.0F, state.flashSeconds - ctx.resource<const scene::Time>().unscaledDeltaSeconds());
    const f32 left = state.flashSeconds / kEpicFlashSeconds;
    // White-gold, as if the sky opened.
    Color color{.r = 1.0F, .g = 0.84F, .b = 0.5F, .a = kEpicFlashAlpha * left * left};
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
            ctx.resource<Pools>().give(ctx.commands(), Pooled::Number, entity);
            --state.floating;
        }
    }
}

// The white flash of hit enemies, the bearer's red flash and flicker when hurt, and the enemies' health bars.
void hitLooks(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, enemy, sprite] : ctx.view<Enemy, scene::SpriteRenderer>()) {
        enemy.flash = std::max(0.0F, enemy.flash - dt);
        sprite.flash = enemy.flash > 0.0F ? Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F} : enemy.wash;
    }
    if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(state.player)) {
        const bool struck = state.hurtCooldown > balance::kHurtCooldown - 0.12F;
        sprite->flash = {.r = 1.0F, .g = 0.1F, .b = 0.1F, .a = struck ? 0.85F : 0.0F};
        // The bearer flickers while safe after a hit.
        const bool flicker =
            state.hurtCooldown > 0.0F && (static_cast<int>(state.hurtCooldown * 20.0F) % 2 == 0);
        sprite->tint.a = flicker || state.dash.safe > 0.0F ? 0.45F : 1.0F;
    }
    for (auto [entity, transform, bar] : ctx.view<scene::Transform, const EnemyBar>()) {
        if (const Enemy* owner = ctx.tryGet<const Enemy>(bar.owner)) {
            transform.scale.x = std::clamp(owner->health / owner->maxHealth, 0.0F, 1.0F);
        }
    }
    // A shield is held toward the bearer, and goes when it has broken.
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    for (auto [entity, transform, held] : ctx.view<scene::Transform, const GuardShield>()) {
        Enemy* owner = ctx.tryGet<Enemy>(held.owner);
        const scene::Transform* at = ctx.tryGet<const scene::Transform>(held.owner);
        if (owner == nullptr || at == nullptr || owner->guardShield != entity) {
            continue; // its goblin fell this frame and took it along
        }
        if (owner->shield == 0) {
            owner->guardShield = {};
            ctx.resource<Pools>().give(ctx.commands(), Pooled::Shield, entity);
            continue;
        }
        const Vec2 toward = bearer != nullptr
                                ? normalizedOr(bearer->position2D() - at->position2D(), {1.0F, 0.0F})
                                : Vec2{1.0F, 0.0F};
        transform.setPosition2D(toward * 0.55F);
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
    } else if (state.phase == RoundPhase::Entrance) {
        // A chief's entrance stops it too; the camera and its shake go on in real time (#511).
        scale = 0.0F;
        state.entranceSeconds += time.unscaledDeltaSeconds();
        if (entranceDone(state.entranceSeconds)) {
            state.phase = RoundPhase::Playing;
            state.bannerLeft = std::min(state.bannerLeft, 1.5F);
        }
    }
    time.setTimeScale(scale);
    if (state.phase == RoundPhase::Playing) {
        tickStreak(state.streak, time.deltaSeconds());
    }
    // The arrival's blaze, shake and light (#491) go with the card screen.
    if (state.phase != RoundPhase::LevelUp) {
        state.sinceArrival = -1.0F;
    } else if (state.sinceArrival >= 0.0F) {
        state.sinceArrival += time.unscaledDeltaSeconds();
    }
    if (state.epicReveal) {
        state.epicReveal = false;
        state.epicBurst = true;
        state.flashSeconds = kEpicFlashSeconds;
        state.sinceArrival = 0.0F;
        state.shakeRequest += 0.9F;
        playSound(ctx, state, ctx.resource<const Art>().epicOffer);
        playSound(ctx, state, ctx.resource<const Art>().epicBass);
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: an EPIC card arrived");
        }
    }
    if (state.hitStopRequest > 0.0F) {
        // Barrel goblins that burst one after another must not freeze the round each time (#507).
        if (const f32 frozen = allowedHitStop(state.hitStops, state.hitStopRequest, state.seconds);
            frozen > 0.0F) {
            time.hitStop(frozen);
        }
        state.hitStopRequest = 0.0F;
    }
    if (state.shakeRequest > 0.0F) {
        if (scene::CameraShake* shake = ctx.tryGet<scene::CameraShake>(state.camera)) {
            shake->add(state.shakeRequest);
        }
        state.shakeRequest = 0.0F;
    }
}

// The archer's clip follows what it does and where it looks: it runs, draws its bow standing, or waits, and
// is a skull once fallen. A new clip, and each shot, starts from the first frame.
void animateBearer(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    scene::SpriteAnimation* animation = ctx.tryGet<scene::SpriteAnimation>(state.player);
    if (animation == nullptr) {
        return;
    }
    const Art& art = ctx.resource<const Art>();
    const auto facing = static_cast<usize>(state.facing);
    const Art::Clip* clip = &art.knightIdle[facing];
    bool again = false;
    if (state.phase == RoundPhase::GameOver) {
        clip = &art.knightDeath;
    } else if (state.moving && state.phase == RoundPhase::Playing) {
        clip = &art.knightRun[facing];
    } else if (state.shootSeconds > 0.0F) {
        clip = &art.knightShoot[state.shot][facing];
        again = state.shownShot != state.shotSerial;
    }
    state.shownShot = state.shotSerial;
    if (animation->clip != *clip || again) {
        animation->clip = *clip;
        animation->play();
    }
}

// Skulls and blasts go once they have played.
// A tree shakes once when the bearer, a goblin or an arrow comes to its trunk.
void rustleTrees(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const Island& island = ctx.resource<const Island>();
    const auto brush = [&](Vec2 at) {
        const teserra::IVec2 cell = island.walk.cellAt(at);
        for (teserra::i32 y = -1; y <= 1; ++y) {
            for (teserra::i32 x = -1; x <= 1; ++x) {
                const ecs::Entity entity = island.treeAt(cell + teserra::IVec2{x, y});
                if (entity == ecs::Entity{}) {
                    continue;
                }
                if (Tree* tree = ctx.tryGet<Tree>(entity);
                    tree != nullptr && teserra::math::length(at - tree->trunk) < kBrush) {
                    tree->touched = true;
                }
            }
        }
    };
    const Vec2 bearer = playerPosition(ctx, state);
    brush(footing(bearer, kFeet));
    for (const auto& [entity, transform, enemy] : ctx.view<const scene::Transform, const Enemy>()) {
        brush(footing(transform.position2D(), specOf(enemy.kind).feet()));
    }
    for (const auto& [entity, transform, bolt] : ctx.view<const scene::Transform, const Bolt>()) {
        brush(footing(transform.position2D(), kFeet));
    }
    for (auto [entity, tree, animation] : ctx.view<Tree, scene::SpriteAnimation>()) {
        if (tree.touched && !tree.occupied && !animation.playing) {
            animation.play();
            // Heard only near the bearer.
            if (teserra::math::length(tree.trunk - bearer) < 7.0F) {
                playSound(ctx, state, ctx.resource<const Art>().rustle);
            }
        }
        tree.occupied = tree.touched;
        tree.touched = false;
    }
}

void clearRemains(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    for (auto [entity, animation, remains] : ctx.view<const scene::SpriteAnimation, Remains>()) {
        remains.seconds += dt;
        if (remains.husk) {
            // What is left of it, which its material reads from the tint; never none, which would not draw.
            if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(entity)) {
                sprite->tint.a = std::max(0.02F, 1.0F - (remains.seconds / kCrumbleSeconds));
            }
            if (remains.seconds >= kCrumbleSeconds) {
                ctx.resource<Pools>().give(ctx.commands(), Pooled::Husk, entity);
                --state.husks;
            }
        } else if (animation.finished || remains.seconds > 3.0F) {
            ctx.resource<Pools>().give(ctx.commands(), Pooled::Remains, entity);
            --state.remains;
        }
    }
}

} // namespace

bool buildArena(scene::Scene& level, const Art& art, u32 stressEnemies, bool autoplay) {
    ecs::World& world = level.world();
    GameState state{.phase = RoundPhase::Loading, .stressEnemies = stressEnemies, .autoplay = autoplay};
    Island island;
    if (!buildIsland(level, art, island)) {
        return false;
    }

    // The bearer: the blue archer.
    state.player = level.spawn();
    level.add<scene::Transform>(state.player, scene::Transform{.position = {island.spawn, 0.0F}});
    level.add<scene::SpriteRenderer>(
        state.player, scene::SpriteRenderer{.layer = layer::kActor, .sortDepth = -(island.spawn.y - kFeet)});
    level.add<scene::Collider>(state.player,
                               scene::Collider{.size = Vec2{0.7F}, .layer = kPlayerLayer, .mask = 0});
    level.add<Player>(state.player);
    level.add<scene::SpriteAnimation>(state.player, scene::SpriteAnimation{.clip = art.knightIdle[0]});

    state.camera = level.spawn();
    level.add<scene::Transform>(state.camera, scene::Transform{.position = {island.spawn, 0.0F}});
    level.add<scene::CameraShake>(state.camera, scene::CameraShake{.maxOffset = 0.35F, .maxRoll = 0.012F});
    level.add<scene::Camera>(
        state.camera,
        scene::Camera{.projection = scene::Orthographic{.height = kViewHeight}, .clearColor = kSea});

    // The puff pool: dust where goblins fall, and a great flare for the Goblin Chief.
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
                                         .startColor = {.r = 0.6F, .g = 0.45F, .b = 0.25F, .a = 0.5F},
                                         .endColor = {.r = 0.4F, .g = 0.3F, .b = 0.2F, .a = 0.0F},
                                         .blend = scene::SpriteBlend::Alpha,
                                         .layer = layer::kLoot});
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
                                      .layer = layer::kBurst});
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
                                     .startColor = {.r = 1.0F, .g = 0.75F, .b = 0.25F, .a = 1.0F},
                                     .endColor = {.r = 0.9F, .g = 0.08F, .b = 0.05F, .a = 0.0F},
                                     .layer = layer::kBurst});
    level.add<Puff>(epic, Puff{.epic = true});
    // Glints on the sea, under the land, and the shadows of clouds over what is lit (#427).
    for (const auto& [material, on, depth] :
         {std::tuple{art.glint, layer::kWater, -1000.0F}, std::tuple{art.clouds, layer::kCloud, 0.0F}}) {
        const ecs::Entity sheet = level.spawn();
        level.add<scene::Transform>(sheet);
        level.add<scene::SpriteRenderer>(sheet, scene::SpriteRenderer{.texture = art.white,
                                                                      .size = Vec2{40.0F, 24.0F},
                                                                      .material = material,
                                                                      .layer = on,
                                                                      .sortDepth = depth});
        scene::setParent(world, sheet, state.camera);
    }
    // The fog drifts over the world, under the flash (#467).
    const ecs::Entity fog = level.spawn();
    level.add<scene::Transform>(fog);
    level.add<scene::SpriteRenderer>(fog, scene::SpriteRenderer{.texture = art.white,
                                                                .size = Vec2{40.0F, 24.0F},
                                                                .material = art.fog,
                                                                .layer = layer::kFog});
    level.add<Fog>(fog);
    scene::setParent(world, fog, state.camera);
    world.resource<scene::Wind>().velocity = {0.22F, 0.0F};

    for (u32 i = 0; i < kMarkers; ++i) {
        const ecs::Entity marker = level.spawn();
        level.add<scene::Transform>(marker);
        level.add<scene::SpriteRenderer>(marker, scene::SpriteRenderer{.texture = art.marker,
                                                                       .size = Vec2{0.8F},
                                                                       .emissive = true,
                                                                       .layer = layer::kMarker,
                                                                       .visible = false});
        level.add<Marker>(marker, Marker{.index = i});
    }

    const ecs::Entity veil = level.spawn();
    level.add<scene::Transform>(veil);
    level.add<scene::SpriteRenderer>(veil, scene::SpriteRenderer{.texture = art.white,
                                                                 .size = Vec2{40.0F, 24.0F},
                                                                 .blend = scene::SpriteBlend::Additive,
                                                                 .emissive = true,
                                                                 .layer = layer::kVeil,
                                                                 .visible = false});
    level.add<ScreenFlash>(veil);
    scene::setParent(world, veil, state.camera);
    // The music, looping on the Music bus for the whole session.
    const ecs::Entity music = level.spawn();
    level.add<scene::AudioSource>(
        music, scene::AudioSource{
                   .clip = art.music, .bus = teserra::audio::Bus::Music, .volume = 0.5F, .loop = true});
    level.add<MusicTrack>(music);
    world.insertResource<GameState>(state);
    world.insertResource<Pools>(poolSizes(stressEnemies));
    world.insertResource<Art>(art);
    world.insertResource<Island>(std::move(island));
    if (autoplay) {
        startAutoplay(world);
    }
    // 2-unit cells hold about four goblins each when they crowd.
    world.insertResource<scene::CollisionSettings>(scene::CollisionSettings{.cellSize = 2.0F});

    using ecs::Phase;
    auto& systems = level.systems();
    systems.add(Phase::Update, "lantern_move_player", movePlayer)
        .readsResource<Art>()
        .readsResource<teserra::audio::Audio>()
        .writesResource<GameState>()
        .writesResource<Island>()
        .reads<scene::Tilemap>()
        .writes<scene::SpriteRenderer>()
        .readsResource<scene::Time>()
        .readsResource<platform::Input>()
        .readsResource<scene::UiScreen>()
        .readsResource<scene::UiSettings>()
        .readsResource<scene::UiPointer>()
        .writes<scene::Transform>();
    systems.add(Phase::Update, "lantern_follow_player", followPlayer)
        .readsResource<GameState>()
        .readsResource<Island>()
        .readsResource<scene::UiScreen>()
        .writes<scene::Transform>()
        .after("lantern_move_player");
    systems.add(Phase::Update, "lantern_markers", pointAway)
        .readsResource<GameState>()
        .readsResource<scene::UiScreen>()
        .reads<Enemy>()
        .reads<Chest>()
        .reads<Rune>()
        .reads<Marker>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .after("lantern_follow_player");
    systems.add(Phase::Update, "lantern_spawn_waves", spawnWaves)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<teserra::audio::Audio>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .reads<scene::Transform>()
        .after("lantern_follow_player");
    systems.add(Phase::Update, "lantern_chase", chase)
        .reads<Bolting>()
        .writesResource<GameState>()
        .writesResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .reads<scene::Tilemap>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::SpriteAnimation>()
        .writes<Enemy>()
        .after("lantern_spawn_waves");
    systems.add(Phase::Update, "lantern_fire", fire)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .reads<Enemy>()
        .reads<Clone>()
        .after("lantern_chase");
    systems.add(Phase::Update, "lantern_hit_enemies", hitEnemies)
        .writesResource<Pools>()
        .writes<Spark>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<scene::UiScreen>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Bolt>()
        .writes<Enemy>()
        .writesResource<ArrowHits>()
        .after("lantern_fire");
    systems.add(Phase::Update, "lantern_rustle_trees", rustleTrees)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<teserra::audio::Audio>()
        .readsResource<Island>()
        .reads<scene::Transform>()
        .reads<Enemy>()
        .reads<Bolt>()
        .writes<Tree>()
        .writes<scene::SpriteAnimation>()
        .after("lantern_hit_enemies");
    systems.add(Phase::Update, "lantern_embers", burnWithEmbers)
        .writesResource<Pools>()
        .writes<Spark>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<Enemy>()
        .reads<Ember>()
        .after("lantern_hit_enemies");
    systems.add(Phase::Update, "lantern_pulse", pulse)
        .writesResource<Pools>()
        .writes<Spark>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::PointLight2D>()
        .writes<Enemy>()
        .writes<Pulse>()
        .reads<Clone>()
        .after("lantern_embers");
    addGold(level);
    addOrbit(level, art);
    addSpitters(level);
    addSwarm(level);
    addAllies(level);
    systems.add(Phase::Update, "lantern_hurt_player", hurtPlayer)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .reads<Enemy>()
        .after("lantern_collect_sparks");
    systems.add(Phase::Update, "lantern_puff_smoke", puffSmoke)
        .writesResource<GameState>()
        .writes<scene::Transform>()
        .writes<scene::ParticleEmitter>()
        .reads<Puff>()
        .after("lantern_hurt_player");
    systems.add(Phase::Update, "lantern_float_numbers", floatNumbers)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .writes<scene::Text>()
        .writes<Floating>()
        .after("lantern_puff_smoke");
    systems.add(Phase::Update, "lantern_hit_looks", hitLooks)
        .writesResource<Pools>()
        .readsResource<GameState>()
        .readsResource<scene::Time>()
        .writes<Enemy>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::Transform>()
        .reads<EnemyBar>()
        .reads<GuardShield>()
        .after("lantern_float_numbers");
    systems.add(Phase::Update, "lantern_weather", weather)
        .readsResource<GameState>()
        .reads<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::ParticleEmitter>()
        .reads<Fog>()
        .reads<Leaves>()
        .after("lantern_hit_looks");
    systems.add(Phase::Update, "lantern_screen_flash", screenFlash)
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .writes<scene::SpriteRenderer>()
        .reads<ScreenFlash>()
        .after("lantern_hit_looks");
    systems.add(Phase::Update, "lantern_animate_bearer", animateBearer)
        .writesResource<GameState>()
        .readsResource<Art>()
        .writes<scene::SpriteAnimation>()
        .after("lantern_hit_looks");
    systems.add(Phase::Update, "lantern_clear_remains", clearRemains)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<scene::Time>()
        .reads<scene::SpriteAnimation>()
        .writes<scene::SpriteRenderer>()
        .writes<Remains>()
        .after("lantern_animate_bearer");
    systems.add(Phase::Update, "lantern_feel", feel)
        .writesResource<GameState>()
        .writesResource<scene::Time>()
        .readsResource<Art>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::CameraShake>()
        .after("lantern_screen_flash");
    addPowers(level, art);
    addLoot(level);
    addEvents(level, art);
    addWeather(level, art);
    addPost(level);
    addChiefs(level);
    addTension(level);
    addRunes(level);
    addWalls(level, art);
    addOmens(level);
    addTrials(level);
    addRelics(level);
    return true;
}

void buildPools(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    if (state.phase == RoundPhase::Loading && !world.resource<Pools>().buildNext(world)) {
        // A demo and a stress run start at once; a player starts on the title screen.
        state.phase = state.autoplay || state.stressEnemies > 0 ? RoundPhase::Playing : RoundPhase::Title;
    }
}

void applyUpgrade(ecs::World& world, GameState& state, Upgrade upgrade) {
    const u32 level = ++state.upgradeLevels[static_cast<usize>(upgrade)];
    const auto taken = [&state](Upgrade of) { return state.upgradeLevels[static_cast<usize>(of)]; };
    switch (upgrade) {
        case Upgrade::Damage:
        case Upgrade::ExtraBolt:
            state.bolts = balance::arrows(taken(Upgrade::ExtraBolt));
            state.damage = balance::arrowDamage(taken(Upgrade::Damage), taken(Upgrade::ExtraBolt));
            break;
        case Upgrade::FireRate:
            state.fireInterval = balance::fireInterval(level);
            break;
        case Upgrade::Speed:
            state.speed = balance::speed(level);
            break;
        case Upgrade::Reach:
            state.pickupRadius = balance::pickupRadius(level);
            break;
        case Upgrade::Pierce:
            state.pierce = level;
            break;
        case Upgrade::Vigor:
            state.maxHealth = balance::maxHealth(level) * state.boons.health;
            state.health =
                std::min(state.maxHealth, state.health + (balance::kVigorHeal * state.boons.healing));
            break;
        case Upgrade::Embers: {
            state.emberDamage = balance::emberDamage(level);
            if (balance::embers(level) == state.embers) {
                break; // the circle is full
            }
            // One more ember; they share the circle evenly.
            const ecs::Entity ember = world.create();
            world.add<scene::Transform>(ember);
            world.add<scene::SpriteRenderer>(ember,
                                             scene::SpriteRenderer{.emissive = true, .layer = layer::kShot});
            addNightLight(world, ember, 2.2F, {.r = 1.0F, .g = 0.5F, .b = 0.15F, .a = 1.0F}, 0.8F);
            world.add<scene::SpriteAnimation>(
                ember, scene::SpriteAnimation{.clip = world.resource<Art>().fire,
                                              .time = 0.17F * static_cast<f32>(state.embers)});
            world.add<Ember>(ember, Ember{.index = state.embers});
            // A faint trail of smoke behind it, left in the world as it circles.
            world.add<scene::ParticleEmitter>(
                ember, scene::ParticleEmitter{.texture = world.resource<Art>().glow,
                                              .rate = 45.0F,
                                              .maxParticles = 48,
                                              .lifetime = 0.35F,
                                              .speed = 0.3F,
                                              .startSize = 0.45F,
                                              .endSize = 0.05F,
                                              .startColor = {.r = 1.0F, .g = 0.4F, .b = 0.05F, .a = 0.35F},
                                              .endColor = {.r = 0.3F, .g = 0.1F, .b = 0.0F, .a = 0.0F},
                                              .blend = scene::SpriteBlend::Alpha,
                                              .layer = layer::kLoot});
            ++state.embers;
            break;
        }
        case Upgrade::Pulse:
            ++state.pulseLevel;
            state.pulseTimer = std::min(state.pulseTimer, 0.5F);
            break;
        case Upgrade::Ricochet:
        case Upgrade::Venom:
        case Upgrade::Frost:
        case Upgrade::Blaze:
        case Upgrade::Storm:
        case Upgrade::Strike:
        case Upgrade::Aura:
        case Upgrade::Bomb:
        case Upgrade::BurnTrail:
        case Upgrade::Ghost:
        case Upgrade::Shield:
        case Upgrade::Orbit:
        case Upgrade::Swarm:
            break; // read from the levels where they act
        case Upgrade::Knockback:
            state.knockback = balance::knockbackFactor(level);
            break;
        case Upgrade::Leech:
            state.leech = balance::leechShare(level);
            break;
        case Upgrade::Might:
            state.might = balance::might(level);
            break;
        case Upgrade::Count:
            break;
    }
    // Two cards taken far enough make an evolved weapon (#441).
    const std::array<bool, kEvolutionCount> before = state.evolutions;
    state.evolutions = evolutionsOf(state.upgradeLevels);
    if (state.has(Evolution::Lance)) {
        // From the plain numbers every time, so a later card does not raise them twice.
        state.damage =
            balance::arrowDamage(taken(Upgrade::Damage), taken(Upgrade::ExtraBolt)) * balance::kLanceDamage;
        state.pierce = taken(Upgrade::Pierce) + balance::kLancePierce;
    }
    for (usize i = 0; i < kEvolutionCount; ++i) {
        if (state.evolutions[i] && !before[i]) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: evolved into the {}",
                             kEvolutions[i].name);
            if (state.seconds > 0.0F) {
                state.banner = kEvolutions[i].banner;
                state.bannerLeft = 3.0F;
                state.shakeRequest += 0.4F;
            }
        }
    }
}

void startAutoplay(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    // Every weapon from the start, so a demo (and a smoke run) shows them all.
    applyUpgrade(world, state, Upgrade::Embers);
    applyUpgrade(world, state, Upgrade::Embers);
    applyUpgrade(world, state, Upgrade::Pulse);
    for (const Upgrade each :
         {Upgrade::Venom,  Upgrade::Frost,     Upgrade::Blaze,     Upgrade::Storm,  Upgrade::Strike,
          Upgrade::Aura,   Upgrade::Ricochet,  Upgrade::Knockback, Upgrade::Leech,  Upgrade::Might,
          Upgrade::Bomb,   Upgrade::BurnTrail, Upgrade::Ghost,     Upgrade::Ghost,  Upgrade::Shield,
          Upgrade::Orbit,  Upgrade::Orbit,     Upgrade::Orbit,     Upgrade::Swarm,  Upgrade::Swarm,
          Upgrade::Swarm,  Upgrade::Might,     Upgrade::Damage,    Upgrade::Damage, Upgrade::Damage,
          Upgrade::Damage, Upgrade::Pierce,    Upgrade::Pierce,    Upgrade::Pierce}) {
        applyUpgrade(world, state, each);
    }
    // A mid-game crowd, a level-up three kills away and the Goblin Chief early, so a demo (and a smoke run)
    // meets them.
    state.level = 10;
    state.xp = state.xpForNextLevel() - 3;
    state.nextLordSeconds = 8.0F;
    state.nextChestSeconds = 3.0F;
}

void applyProgress(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    const Progress* progress = world.tryResource<Progress>();
    // A demo has every card and no perks, so that it shows the same on every machine.
    if (progress == nullptr || state.autoplay || state.stressEnemies > 0) {
        return;
    }
    state.lockedCards = lockedCards(*progress);
    state.lantern = progress->lantern;
    state.extraRerolls = progress->perk(Perk::Rerolls);
    state.rerollsLeft = 1 + state.extraRerolls;
    state.maxHealth = balance::kHealth + (kVitalityHealth * static_cast<f32>(progress->perk(Perk::Vitality)));
    state.health = state.maxHealth;
    for (const Upgrade card : headStartCards(progress->perk(Perk::HeadStart))) {
        if (card != Upgrade::Count) {
            applyUpgrade(world, state, card);
        }
    }
}

void scoreRound(ecs::World& world) {
    GameState& state = world.resource<GameState>();
    Progress* progress = world.tryResource<Progress>();
    // A round of a few seconds, which a click on the wrong button ends, is not counted.
    if (progress == nullptr || state.scored || state.autoplay || state.stressEnemies > 0 ||
        state.seconds < kShortestRound) {
        return;
    }
    state.scored = true;
    state.report = finishRound(*progress, {.seconds = state.seconds,
                                           .kills = state.kills,
                                           .chiefs = state.lordsBanished,
                                           .weaponKills = state.weaponKills});
}

void restart(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (auto [entity, enemy] : world.view<Enemy>()) {
        // The collision grid still has it for a frame, in which nothing may find it alive.
        enemy.health = 0.0F;
        if (!enemy.barBack.isNull()) {
            doomed.push_back(enemy.barBack);
        }
        enemy.guardShield = {};
        enemy.barBack = {};
        enemy.barFill = {};
        doomed.push_back(entity);
    }
    for (const auto& [entity, bar] : world.view<const EnemyBar>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, held] : world.view<const GuardShield>()) {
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
    for (const auto& [entity, remains] : world.view<const Remains>()) {
        doomed.push_back(entity);
    }
    Pools& pools = world.resource<Pools>();
    for (const ecs::Entity entity : doomed) {
        pools.discard(world, entity);
    }
    clearPowers(world);
    clearSpits(world);
    clearOrbit(world);
    clearSwarm(world);
    clearAllies(world);
    clearChiefs(world);
    clearTrials(world);
    clearRunes(world);
    clearWalls(world);
    clearLoot(world);
    clearEvents(world);
    clearWeather(world);
    const GameState old = world.resource<GameState>();
    world.resource<GameState>() = GameState{.player = old.player,
                                            .camera = old.camera,
                                            .bestSeconds = old.bestSeconds,
                                            .bestKills = old.bestKills,
                                            .seed = old.seed,
                                            .offerSerial = old.offerSerial,
                                            .muted = old.muted,
                                            .fog = old.fog,
                                            .fullscreen = old.fullscreen,
                                            .musicVolume = old.musicVolume,
                                            .effectsVolume = old.effectsVolume,
                                            .forcedWeather = old.forcedWeather,
                                            .stressEnemies = old.stressEnemies,
                                            .autoplay = old.autoplay};
    if (old.autoplay) {
        startAutoplay(world);
    }
    applyProgress(world);
    Island& island = world.resource<Island>();
    island.wanderSeconds = 0.0F;
    if (auto* transform = world.tryGet<scene::Transform>(old.player)) {
        transform->setPosition2D(island.spawn);
    }
    if (auto* sprite = world.tryGet<scene::SpriteRenderer>(old.player)) {
        sprite->sortDepth = -(island.spawn.y - kFeet);
    }
}

} // namespace lantern
