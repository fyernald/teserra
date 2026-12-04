// The Goblin Chief's moves in the world (#492): the marks that warn of them, the charge, the leap and slam,
// and the rage. The rules are in chief.hpp.

#include "chief.hpp"

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace lantern {

/// A chief's own: its mind, where it stands (a leap lifts it off that), and where its move goes.
struct Chief {
    ChiefMind mind{};
    teserra::Vec2 ground{};
    teserra::Vec2 from{};
    teserra::Vec2 aim{};
    /// Seconds until its rage raises dust again.
    teserra::f32 fumeIn = 0.0F;
};

/// A mark on the ground: a warning, or the wave of a landing. Gone with its time or its chief.
struct ChiefMark {
    teserra::ecs::Entity owner{};
    teserra::f32 left = 0.0F;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Chief, "LanternChief");
TESERRA_COMPONENT(lantern::ChiefMark, "LanternChiefMark");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::f32;
using teserra::Vec2;
using teserra::Vec3;
using teserra::math::length;

namespace {

/// How far below its position the chief's feet are.
constexpr f32 kChiefFeet = kFeet * balance::kChiefScale;
constexpr Color kWarning{.r = 1.0F, .g = 0.12F, .b = 0.05F, .a = 0.85F};
constexpr Color kRage{.r = 1.0F, .g = 0.55F, .b = 0.45F, .a = 1.0F};

// Where walking straight from `from` to `to` gets: walls stop it, so what is marked is what happens.
Vec2 reach(const scene::TilemapQuery& query, const scene::TilemapLayer& walls, Vec2 from, Vec2 to) {
    constexpr f32 kStep = 0.2F;
    const Vec2 way = to - from;
    const auto steps = static_cast<int>(std::ceil(length(way) / kStep));
    Vec2 at = from;
    for (int i = 0; i < steps; ++i) {
        at = walk(query, walls, at, way / static_cast<f32>(steps), balance::kChiefWidth, kChiefFeet);
    }
    return at;
}

// A sprite flat on the ground that goes with its time.
ecs::Entity mark(ecs::SystemContext& ctx, ecs::Entity owner, f32 seconds, const Art::Image& image, Vec2 at,
                 Vec2 size, Color tint, f32 angle = 0.0F) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity entity = commands.create();
    scene::Transform transform{.position = {at, 0.0F}};
    transform.setRotation2D(angle);
    commands.add<scene::Transform>(entity, transform);
    commands.add<scene::SpriteRenderer>(
        entity, scene::SpriteRenderer{
                    .texture = image, .size = size, .tint = tint, .emissive = true, .layer = layer::kRing});
    commands.add<ChiefMark>(entity, ChiefMark{.owner = owner, .left = seconds});
    return entity;
}

void growMark(ecs::SystemContext& ctx, ecs::Entity entity, f32 from, f32 seconds) {
    scene::Tween tween;
    static_cast<void>(tween.add(
        scene::TweenTrack::scale(Vec3{from, from, 1.0F}, Vec3{1.0F}, seconds, teserra::Ease::CubicOut)));
    ctx.commands().add<scene::Tween>(entity, tween);
}

// The warning of the move it just chose, and where it will go.
void warn(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, Chief& chief,
          const scene::TilemapQuery& query, const scene::TilemapLayer& walls, Vec2 bearerFeet) {
    const Vec2 feet = footing(chief.ground, kChiefFeet);
    const Vec2 lift = chief.ground - feet;
    const Vec2 toBearer = bearerFeet - feet;
    const f32 distance = std::max(length(toBearer), 0.001F);
    chief.from = chief.ground;
    const f32 seconds = warnSeconds(chief.mind.move);
    if (chief.mind.move == ChiefMove::Charge) {
        const f32 rush = balance::kChargeSpeed * balance::kChargeSeconds;
        const Vec2 way = toBearer / distance;
        chief.aim = way; // a charge keeps its heading to the end
        const Vec2 end = footing(reach(query, walls, chief.ground, chief.ground + (way * rush)), kChiefFeet);
        const f32 run = length(end - feet);
        Color lane = kWarning;
        lane.a = 0.48F;
        mark(ctx, owner, seconds, art.white, feet + ((end - feet) * 0.5F),
             Vec2{run + balance::kChiefWidth, balance::kChiefWidth * 1.2F}, lane, std::atan2(way.y, way.x));
    } else {
        const Vec2 to = distance > balance::kLeapReach ? feet + (toBearer * (balance::kLeapReach / distance))
                                                       : bearerFeet;
        chief.aim = reach(query, walls, chief.ground, to + lift);
        const Vec2 spot = footing(chief.aim, kChiefFeet);
        const Vec2 size{balance::kSlamRadius * 2.0F};
        Color pool = kWarning;
        pool.a = 0.28F;
        mark(ctx, owner, seconds + balance::kLeapSeconds, art.glow, spot, size, pool);
        growMark(ctx, mark(ctx, owner, seconds + balance::kLeapSeconds, art.ring, spot, size, kWarning), 0.3F,
                 seconds);
    }
    playSound(ctx, state, art.lordRoar, 0.35F, 1.15F);
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush chief: {} at {:.0f} s",
                         chief.mind.move == ChiefMove::Charge ? "charges" : "leaps", state.seconds);
    }
}

// The landing: whoever stands near is hurt, the ground shakes and a wave runs out.
void slam(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, const Chief& chief,
          Vec2 bearerFeet) {
    const Vec2 spot = footing(chief.ground, kChiefFeet);
    if (length(bearerFeet - spot) < balance::kSlamRadius) {
        hurtBearer(ctx, state, balance::kSlamDamage);
    }
    growMark(ctx,
             mark(ctx, owner, 0.3F, art.ring, spot, Vec2{balance::kSlamRadius * 2.3F},
                  {.r = 1.0F, .g = 0.85F, .b = 0.6F, .a = 1.0F}),
             0.2F, 0.28F);
    for (int i = 0; i < 10; ++i) {
        const f32 angle = 6.2831853F * static_cast<f32>(i) / 10.0F;
        puffAt(state, spot + (Vec2{std::cos(angle), std::sin(angle) * 0.7F} * balance::kSlamRadius));
    }
    state.shakeRequest += 0.8F;
    state.hitStopRequest = std::max(state.hitStopRequest, 0.07F);
    state.sinceSlam = 0.0F;
    playSound(ctx, state, art.blast, 0.7F, 0.9F);
    playSound(ctx, state, art.epicBass, 0.6F);
}

void enrage(ecs::SystemContext& ctx, GameState& state, const Art& art, Enemy& enemy, Vec2 at) {
    enemy.speed *= balance::kChiefRagePace;
    announce(ctx, state, at, "THE CHIEF RAGES!");
    playSound(ctx, state, art.lordRoar);
    state.shakeRequest += 0.5F;
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush chief: rages at {:.0f} s", state.seconds);
    }
}

void chiefs(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    state.chiefRaging = false;
    if (state.sinceSlam >= 0.0F) {
        state.sinceSlam += dt;
    }
    // Marks go with their time, and their chief.
    for (auto [entity, each] : ctx.view<ChiefMark>()) {
        each.left -= dt;
        if (each.left <= 0.0F || ctx.tryGet<const Enemy>(each.owner) == nullptr) {
            ctx.commands().destroy(entity);
        }
    }
    // A chief that has just come gets its mind.
    for (auto [entity, transform, enemy] : ctx.view<const scene::Transform, const Enemy>()) {
        if (enemy.kind == EnemyKind::Lord && ctx.tryGet<const Chief>(entity) == nullptr) {
            ctx.commands().add<Chief>(entity, Chief{.ground = transform.position2D()});
        }
    }
    const Island& island = ctx.resource<const Island>();
    const scene::Tilemap* map = ctx.tryGet<const scene::Tilemap>(island.map);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (walls == nullptr || player == nullptr) {
        return;
    }
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    const Vec2 bearerFeet = footing(player->position2D(), kFeet);
    const Art& art = ctx.resource<const Art>();
    for (auto [entity, transform, enemy, chief, sprite, animation] :
         ctx.view<scene::Transform, Enemy, Chief, scene::SpriteRenderer, scene::SpriteAnimation>()) {
        state.chiefRaging = state.chiefRaging || chief.mind.raging;
        sprite.tint = chief.mind.raging ? kRage : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        if (enemy.pace == 0.0F) {
            continue; // frozen: its move waits
        }
        if (!enemy.held) {
            chief.ground = transform.position2D(); // walking is the crowd's business
        }
        const Vec2 feet = footing(chief.ground, kChiefFeet);
        const ChiefStep step =
            tickChief(chief.mind, dt, length(bearerFeet - feet), enemy.health / enemy.maxHealth);
        if (step.enraged) {
            enrage(ctx, state, art, enemy, chief.ground);
        }
        if (step.warned) {
            enemy.held = true;
            enemy.velocity = {};
            warn(ctx, state, art, entity, chief, query, *walls, bearerFeet);
            enemy.facing = bearerFeet.x < feet.x ? Facing::Left : Facing::Right;
        }
        if (chief.mind.raging) {
            chief.fumeIn -= dt;
            if (chief.fumeIn <= 0.0F) {
                chief.fumeIn = 0.35F;
                puffAt(state, feet);
            }
        }
        const bool landed = step.finished && chief.mind.move == ChiefMove::Slam;
        if (enemy.held && (chief.mind.stage == ChiefStage::Act || step.finished)) {
            Vec2 to = chief.ground;
            if (chief.mind.move == ChiefMove::Charge && !step.finished) {
                // Cold does not shorten it: the lane on the ground said how far it goes.
                to = chief.ground + (chief.aim * (balance::kChargeSpeed * dt));
            } else if (chief.mind.move == ChiefMove::Slam) {
                const f32 along = step.finished ? 1.0F : 1.0F - (chief.mind.left / balance::kLeapSeconds);
                to = chief.from + ((chief.aim - chief.from) * along);
            }
            chief.ground =
                walk(query, *walls, chief.ground, to - chief.ground, balance::kChiefWidth, kChiefFeet);
            const f32 along = 1.0F - (chief.mind.left / balance::kLeapSeconds);
            const f32 up = chief.mind.move == ChiefMove::Slam && !step.finished ? leapHeight(along) : 0.0F;
            transform.setPosition2D(chief.ground + Vec2{0.0F, up});
            sprite.sortDepth = -(chief.ground.y - kChiefFeet);
            if (state.autoplay) {
                checkGround(state, canStand(island, chief.ground, balance::kChiefWidth, kChiefFeet, -0.01F));
            }
            if (chief.mind.move == ChiefMove::Charge && !step.finished) {
                if (length(bearerFeet - footing(chief.ground, kChiefFeet)) < balance::kChargeHit) {
                    hurtBearer(ctx, state, balance::kChargeDamage);
                }
                puffAt(state, footing(chief.ground, kChiefFeet));
            }
        }
        if (landed) {
            slam(ctx, state, art, entity, chief, bearerFeet);
        }
        if (step.finished) {
            enemy.held = false;
        }
        if (!enemy.held) {
            continue;
        }
        // While held it flashes its warning and swings; a charge runs.
        if (chief.mind.stage == ChiefStage::Warn) {
            sprite.flash = {
                .r = 1.0F, .g = 0.85F, .b = 0.2F, .a = 0.35F + (0.3F * std::sin(chief.mind.left * 28.0F))};
        }
        const bool runs = chief.mind.stage == ChiefStage::Act && chief.mind.move == ChiefMove::Charge;
        const EnemyAction action = runs ? EnemyAction::Run : EnemyAction::Attack;
        const Art::Clip& clip =
            art.enemies[static_cast<teserra::usize>(EnemyKind::Lord)][static_cast<teserra::usize>(action)]
                       [static_cast<teserra::usize>(enemy.facing)];
        enemy.action = action;
        if (animation.clip != clip) {
            animation.clip = clip;
        }
    }
}

} // namespace

void addChiefs(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_chiefs", chiefs)
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Tilemap>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::SpriteAnimation>()
        .writes<Enemy>()
        .writes<Chief>()
        .writes<ChiefMark>()
        .after("lantern_hit_looks")
        .before("lantern_feel");
}

void clearChiefs(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, each] : world.view<const ChiefMark>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
