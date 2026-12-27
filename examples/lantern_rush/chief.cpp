// The Goblin Chief's moves in the world (#492): the marks that warn of them, the charge, the leap and slam,
// the rage, and each weather's own attack (#493). The rules are in chief.hpp.

#include "chief.hpp"

#include "combat.hpp"
#include "weather.hpp"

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
    /// The weather whose attack it last warned of (#493).
    Weather weather = Weather::Clear;
    /// What goes with it on the ground while a move lasts: the shadow of a leap (#515), the dirt of a burrow
    /// (#514); gone when the move is.
    teserra::ecs::Entity shadow{};
    /// Whether the spot of its burrow is locked already, and seconds until its dirt puffs again.
    bool locked = false;
    teserra::f32 dustIn = 0.0F;
    /// For a chief's clone (#516): the chief it copies (none for the chief itself), and its age.
    teserra::ecs::Entity of{};
    teserra::f32 age = 0.0F;
};

/// What a weather's attack leaves in the world to hurt the bearer.
enum class Hazard : teserra::u8 {
    Flame, ///< crawls, leaving embers
    Ember, ///< burns where it was left
    Bolt,  ///< a marked spot that lightning strikes
    Wave,  ///< a ring of water that spreads
};

struct ChiefHazard {
    Hazard kind = Hazard::Ember;
    /// Where its middle is, on the ground, and the way a flame crawls.
    teserra::Vec2 at{};
    teserra::Vec2 way{};
    /// Seconds left; for a wave its age, negative until it leaves.
    teserra::f32 time = 0.0F;
    /// How far a flame has come since its last ember.
    teserra::f32 since = 0.0F;
};

/// A mark on the ground: a warning, or the wave of a landing. Gone with its time or its chief.
struct ChiefMark {
    teserra::ecs::Entity owner{};
    teserra::f32 left = 0.0F;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Chief, "LanternChief");
TESERRA_COMPONENT(lantern::ChiefMark, "LanternChiefMark");
TESERRA_COMPONENT(lantern::ChiefHazard, "LanternChiefHazard");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::f32;
using teserra::u32;
using teserra::Vec2;
using teserra::Vec3;
using teserra::math::length;

namespace {

/// How far below its position the chief's feet are.
constexpr f32 kChiefFeet = kFeet * balance::kChiefScale;
constexpr Color kShadow{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.45F};
constexpr Vec2 kShadowSize{2.8F, 1.0F};
constexpr Color kDirt{.r = 0.38F, .g = 0.24F, .b = 0.12F, .a = 0.7F};
/// How far from a wall a leap comes down at least.
constexpr f32 kLandingSlack = 0.02F;
constexpr Color kWarning{.r = 1.0F, .g = 0.12F, .b = 0.05F, .a = 0.85F};
constexpr Color kRage{.r = 1.0F, .g = 0.55F, .b = 0.45F, .a = 1.0F};
/// The chief's fire is red, to be told from the bearer's own trail.
constexpr Color kFoeFire{.r = 1.0F, .g = 0.28F, .b = 0.16F, .a = 1.0F};
constexpr Color kBoltWarning{.r = 1.0F, .g = 0.9F, .b = 0.25F, .a = 0.9F};
constexpr Color kWater{.r = 0.35F, .g = 0.75F, .b = 1.0F, .a = 0.95F};
/// How high above its spot a bolt starts.
constexpr f32 kBoltHeight = 6.0F;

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
                 Vec2 size, Color tint, f32 angle = 0.0F, teserra::i16 on = layer::kRing) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity entity = commands.create();
    scene::Transform transform{.position = {at, 0.0F}};
    transform.setRotation2D(angle);
    commands.add<scene::Transform>(entity, transform);
    commands.add<scene::SpriteRenderer>(
        entity,
        scene::SpriteRenderer{.texture = image, .size = size, .tint = tint, .emissive = true, .layer = on});
    commands.add<ChiefMark>(entity, ChiefMark{.owner = owner, .left = seconds});
    return entity;
}

void growMark(ecs::SystemContext& ctx, ecs::Entity entity, f32 from, f32 seconds) {
    scene::Tween tween;
    static_cast<void>(tween.add(
        scene::TweenTrack::scale(Vec3{from, from, 1.0F}, Vec3{1.0F}, seconds, teserra::Ease::CubicOut)));
    ctx.commands().add<scene::Tween>(entity, tween);
}

// A red fire on the ground, the chief's: a crawling head or what it leaves, drawn at `scale` of its clip
// (which decides the sprite's size).
void foeFire(ecs::SystemContext& ctx, GameState& state, const Art& art, const ChiefHazard& hazard,
             f32 scale) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity fire = commands.create();
    commands.add<scene::Transform>(fire,
                                   scene::Transform{.position = {hazard.at + Vec2{0.0F, scale * 0.33F}, 0.0F},
                                                    .scale = {scale, scale, 1.0F}});
    commands.add<scene::SpriteRenderer>(
        fire, scene::SpriteRenderer{.tint = kFoeFire, .emissive = true, .layer = layer::kRing});
    commands.add<scene::SpriteAnimation>(fire,
                                         scene::SpriteAnimation{.clip = art.fire, .time = state.random()});
    addNightLight(commands, fire, 1.5F, kFoeFire, 0.7F);
    commands.add<HeatSource>(fire, HeatSource{.reach = 1.1F, .push = 2.5F});
    commands.add<ChiefHazard>(fire, hazard);
}

// The warning of a weather's attack, from the chief on the ground at `feet`; lightning's spots are laid now.
void warnSignature(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, Chief& chief,
                   Vec2 feet, Vec2 bearerFeet) {
    const f32 seconds = warnSeconds(ChiefMove::Signature, chief.mind.number, chief.mind.raging);
    const Vec2 toBearer = bearerFeet - feet;
    chief.aim = toBearer / std::max(length(toBearer), 0.001F);
    if (chief.weather == Weather::Night) {
        const f32 run = balance::kFlameSpeed * balance::kFlameSeconds;
        Color lane = kWarning;
        lane.a = 0.4F;
        for (teserra::u32 i = 0; i < balance::kFlameTrails; ++i) {
            const Vec2 way = flameWay(chief.aim, i);
            mark(ctx, owner, seconds, art.white, feet + (way * (run * 0.5F)),
                 Vec2{run, balance::kFlameRadius * 1.6F}, lane, std::atan2(way.y, way.x));
        }
    } else if (chief.weather == Weather::Wind) {
        for (teserra::u32 i = 0; i < balance::kLightningSpots; ++i) {
            const f32 turn = state.random();
            const Vec2 spot = boltSpot(bearerFeet, i, turn, state.random());
            const f32 first =
                std::max(balance::kLeastWarnSeconds,
                         balance::kLightningDelay * quickness(chief.mind.number, chief.mind.raging));
            const f32 fuse = first + (static_cast<f32>(i) * balance::kLightningStagger);
            ecs::Commands& commands = ctx.commands();
            const ecs::Entity ring = commands.create();
            commands.add<scene::Transform>(ring, scene::Transform{.position = {spot, 0.0F}});
            commands.add<scene::SpriteRenderer>(
                ring, scene::SpriteRenderer{.texture = art.ring,
                                            .size = Vec2{balance::kLightningRadius * 2.0F},
                                            .tint = kBoltWarning,
                                            .emissive = true,
                                            .layer = layer::kRing});
            commands.add<ChiefHazard>(ring, ChiefHazard{.kind = Hazard::Bolt, .at = spot, .time = fuse});
            Color pool = kBoltWarning;
            pool.a = 0.22F;
            mark(ctx, owner, fuse, art.glow, spot, Vec2{balance::kLightningRadius * 2.0F}, pool);
        }
    } else {
        growMark(ctx, mark(ctx, owner, seconds, art.ring, feet, Vec2{balance::kWaveFrom * 4.0F}, kWater),
                 0.25F, seconds);
    }
}

// The attack itself, once the warning is over.
void release(ecs::SystemContext& ctx, GameState& state, const Art& art, const Chief& chief, Vec2 feet) {
    if (chief.weather == Weather::Night) {
        for (teserra::u32 i = 0; i < balance::kFlameTrails; ++i) {
            foeFire(ctx, state, art,
                    {.kind = Hazard::Flame,
                     .at = feet,
                     .way = flameWay(chief.aim, i),
                     .time = balance::kFlameSeconds},
                    1.0F);
        }
        state.shakeRequest += 0.4F;
        playSound(ctx, state, art.blast, 0.5F, 0.9F);
    } else if (chief.weather == Weather::Rain) {
        for (teserra::u32 i = 0; i < balance::kWaves; ++i) {
            ecs::Commands& commands = ctx.commands();
            const ecs::Entity wave = commands.create();
            commands.add<scene::Transform>(wave, scene::Transform{.position = {feet, 0.0F}});
            commands.add<scene::SpriteRenderer>(wave, scene::SpriteRenderer{.texture = art.ring,
                                                                            .tint = kWater,
                                                                            .emissive = true,
                                                                            .layer = layer::kRing,
                                                                            .visible = false});
            commands.add<ChiefHazard>(wave, ChiefHazard{.kind = Hazard::Wave,
                                                        .at = feet,
                                                        .time = -static_cast<f32>(i) * balance::kWaveGap});
        }
        state.shakeRequest += 0.3F;
        playSound(ctx, state, art.pulse, 0.8F, 0.9F);
    }
}

// Lightning from the sky onto `spot`.
void strikeDown(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 spot) {
    constexpr int kPieces = 6;
    constexpr f32 kPiece = kBoltHeight / kPieces;
    for (int i = 0; i < kPieces; ++i) {
        mark(ctx, state.lord, 0.16F, art.zap[static_cast<teserra::usize>(i) % art.zap.size()],
             spot + Vec2{0.0F, (static_cast<f32>(i) + 0.5F) * kPiece}, Vec2{kPiece, 0.9F},
             {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}, 1.5707963F, layer::kBurst);
    }
    puffAt(state, spot);
    state.shakeRequest += 0.2F;
    playSound(ctx, state, art.blast, 0.45F, 1.15F);
}

// The weathers' attacks as they run: they crawl, strike, spread and burn out, and hurt whom they reach.
void hazards(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island, Vec2 bearerFeet,
             f32 dt) {
    for (auto [entity, transform, sprite, hazard] :
         ctx.view<scene::Transform, scene::SpriteRenderer, ChiefHazard>()) {
        const f32 distance = length(bearerFeet - hazard.at);
        switch (hazard.kind) {
            case Hazard::Flame: {
                hazard.time -= dt;
                const Vec2 next = hazard.at + (hazard.way * (balance::kFlameSpeed * dt));
                // It dies against what stands, and over water.
                if (hazard.time <= 0.0F || island.walk.blocked(island.walk.cellAt(next))) {
                    ctx.commands().destroy(entity);
                    break;
                }
                hazard.at = next;
                hazard.since += balance::kFlameSpeed * dt;
                transform.setPosition2D(next + Vec2{0.0F, 0.33F});
                if (hazard.since >= balance::kFlameStep) {
                    hazard.since = 0.0F;
                    foeFire(ctx, state, art,
                            {.kind = Hazard::Ember, .at = next, .time = balance::kEmberSeconds}, 0.75F);
                }
                if (distance < balance::kFlameRadius) {
                    hurtBearer(ctx, state, balance::chiefHit(balance::kFlameDamage, state.lords));
                }
                break;
            }
            case Hazard::Ember:
                hazard.time -= dt;
                if (hazard.time <= 0.0F) {
                    ctx.commands().destroy(entity);
                    break;
                }
                sprite.tint.a = std::min(1.0F, hazard.time * 2.5F);
                if (distance < balance::kFlameRadius) {
                    hurtBearer(ctx, state, balance::chiefHit(balance::kFlameDamage, state.lords));
                }
                break;
            case Hazard::Bolt:
                hazard.time -= dt;
                if (hazard.time <= 0.0F) {
                    strikeDown(ctx, state, art, hazard.at);
                    if (distance < balance::kLightningRadius) {
                        hurtBearer(ctx, state, balance::chiefHit(balance::kLightningDamage, state.lords));
                    }
                    ctx.commands().destroy(entity);
                    break;
                }
                sprite.tint.a = 0.55F + (0.4F * std::sin(hazard.time * 30.0F));
                break;
            case Hazard::Wave: {
                hazard.time += dt;
                if (hazard.time < 0.0F) {
                    break;
                }
                const f32 radius = waveRadius(hazard.time);
                if (radius > balance::kWaveReach) {
                    ctx.commands().destroy(entity);
                    break;
                }
                sprite.visible = true;
                sprite.size = Vec2{(radius + balance::kWaveHalf) * 2.0F};
                sprite.tint.a = std::min(1.0F, (balance::kWaveReach - radius) * 0.5F);
                if (waveCatches(radius, distance)) {
                    hurtBearer(ctx, state, balance::chiefHit(balance::kWaveDamage, state.lords));
                }
                break;
            }
        }
    }
}

// The warning of the move it just chose, and where it will go.
void warn(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island, ecs::Entity owner,
          Chief& chief, const scene::TilemapQuery& query, const scene::TilemapLayer& walls, Vec2 bearerFeet,
          bool loud = true) {
    const Vec2 feet = footing(chief.ground, kChiefFeet);
    const Vec2 lift = chief.ground - feet;
    const Vec2 toBearer = bearerFeet - feet;
    const f32 distance = std::max(length(toBearer), 0.001F);
    chief.from = chief.ground;
    const f32 seconds = warnSeconds(chief.mind.move, chief.mind.number, chief.mind.raging);
    if (chief.mind.move == ChiefMove::Signature) {
        chief.weather = state.lastWeather;
        warnSignature(ctx, state, art, owner, chief, feet, bearerFeet);
    } else if (chief.mind.move == ChiefMove::Charge) {
        const f32 rush = balance::kChargeSpeed * balance::kChargeSeconds;
        const Vec2 way = toBearer / distance;
        chief.aim = way; // a charge keeps its heading to the end
        const Vec2 end = footing(reach(query, walls, chief.ground, chief.ground + (way * rush)), kChiefFeet);
        const f32 run = length(end - feet);
        Color lane = kWarning;
        lane.a = 0.48F;
        mark(ctx, owner, seconds, art.white, feet + ((end - feet) * 0.5F),
             Vec2{run + balance::kChiefWidth, balance::kChiefWidth * 1.2F}, lane, std::atan2(way.y, way.x));
    } else if (chief.mind.move == ChiefMove::Burrow) {
        growMark(ctx, mark(ctx, owner, seconds, art.glow, feet, Vec2{balance::kBurstRadius * 1.4F}, kDirt),
                 0.3F, seconds);
        for (int i = 0; i < 6; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 6.0F;
            puffAt(state, feet + (Vec2{std::cos(angle), std::sin(angle) * 0.7F} * 0.9F));
        }
    } else {
        // A leap goes over whatever is in the way and comes down on free ground (#515).
        chief.aim = landingSpot(chief.ground, bearerFeet + lift, balance::kLeapReach, [&](Vec2 at) {
            return canStand(island, at, balance::kChiefWidth, kChiefFeet, kLandingSlack);
        });
        const Vec2 spot = footing(chief.aim, kChiefFeet);
        const Vec2 size{balance::kSlamRadius * 2.0F};
        Color pool = kWarning;
        pool.a = 0.28F;
        mark(ctx, owner, seconds + balance::kLeapSeconds, art.glow, spot, size, pool);
        growMark(ctx, mark(ctx, owner, seconds + balance::kLeapSeconds, art.ring, spot, size, kWarning), 0.3F,
                 seconds);
    }
    if (!loud) {
        return;
    }
    playSound(ctx, state, art.lordRoar, 0.35F, 1.15F);
    if (state.autoplay) {
        std::string_view what = chief.mind.move == ChiefMove::Charge ? "charges" : "leaps";
        if (chief.mind.move == ChiefMove::Burrow) {
            what = "burrows";
        }
        if (chief.mind.move == ChiefMove::Signature) {
            what = chief.weather == Weather::Night  ? "calls flames"
                   : chief.weather == Weather::Wind ? "calls lightning"
                                                    : "calls water";
        }
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush chief: {} at {:.0f} s", what,
                         state.seconds);
    }
}

// The landing: whoever stands near is hurt, the ground shakes and a wave runs out.
void slam(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, const Chief& chief,
          Vec2 bearerFeet) {
    const Vec2 spot = footing(chief.ground, kChiefFeet);
    if (chief.of != ecs::Entity{}) {
        // A clone's leap lands in puffs and hurts nobody (#516).
        for (int i = 0; i < 10; ++i) {
            const f32 angle = 6.2831853F * static_cast<f32>(i) / 10.0F;
            puffAt(state, spot + (Vec2{std::cos(angle), std::sin(angle) * 0.7F} * balance::kSlamRadius));
        }
        return;
    }
    if (length(bearerFeet - spot) < balance::kSlamRadius) {
        hurtBearer(ctx, state, balance::chiefHit(balance::kSlamDamage, state.lords));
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
    addRipple(state.ripples, spot, balance::kChiefRipple);
    playSound(ctx, state, art.blast, 0.7F, 0.9F);
    playSound(ctx, state, art.epicBass, 0.6F);
}

// A sprite on the ground that goes with the chief while its move lasts: made on the first call, moved, sized
// and tinted on the ones after.
void follow(ecs::SystemContext& ctx, const Art& art, ecs::Entity owner, Chief& chief, Vec2 spot, Vec2 size,
            Color tint, f32 seconds) {
    if (chief.shadow == ecs::Entity{}) {
        ecs::Commands& commands = ctx.commands();
        chief.shadow = commands.create();
        commands.add<scene::Transform>(chief.shadow, scene::Transform{.position = {spot, 0.0F}});
        commands.add<scene::SpriteRenderer>(
            chief.shadow,
            scene::SpriteRenderer{.texture = art.glow, .size = size, .tint = tint, .layer = layer::kRing});
        commands.add<ChiefMark>(chief.shadow, ChiefMark{.owner = owner, .left = seconds});
        return;
    }
    if (auto* transform = ctx.tryGet<scene::Transform>(chief.shadow)) {
        transform->setPosition2D(spot);
    }
    if (auto* sprite = ctx.tryGet<scene::SpriteRenderer>(chief.shadow)) {
        sprite->size = size;
        sprite->tint = tint;
    }
}

// The end of a move: what went with it goes, unless its time ran out first (a chief held still by cold waits
// in its move while the marks go on). A mark whose time ran out this very frame is still there, but chiefs()
// has destroyed it already (#911).
void letGo(ecs::SystemContext& ctx, Chief& chief) {
    if (chief.shadow != ecs::Entity{}) {
        const ChiefMark* shadow = ctx.tryGet<const ChiefMark>(chief.shadow);
        if (shadow != nullptr && shadow->left > 0.0F) {
            ctx.commands().destroy(chief.shadow);
        }
        chief.shadow = {};
    }
}

// The shadow of a leaping chief, on the ground under it and smaller the higher it is.
void castShadow(ecs::SystemContext& ctx, const Art& art, ecs::Entity owner, Chief& chief, f32 up) {
    const Vec2 size = kShadowSize * (1.0F - (0.3F * up / balance::kLeapHeight));
    follow(ctx, art, owner, chief, footing(chief.ground, kChiefFeet), size, kShadow,
           balance::kLeapSeconds + 0.2F);
}

// The dirt that shows where a burrowing chief is, growing until its spot locks and then red.
void turnDirt(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, Chief& chief) {
    const Vec2 spot = footing(chief.ground, kChiefFeet);
    const bool locked = burrowLocked(chief.mind.left);
    const f32 radius = burrowMarkRadius(chief.mind.left);
    Color tint = locked ? kWarning : kDirt;
    tint.a = locked ? 0.4F : 0.7F;
    follow(ctx, art, owner, chief, spot, Vec2{radius * 2.0F, radius * 1.4F}, tint,
           actSeconds(ChiefMove::Burrow) + 0.2F);
    if (locked && !chief.locked) {
        chief.locked = true;
        growMark(ctx,
                 mark(ctx, owner, balance::kBurrowLockSeconds, art.ring, spot,
                      Vec2{balance::kBurstRadius * 2.0F}, kWarning),
                 0.4F, balance::kBurrowLockSeconds);
        playSound(ctx, state, art.lordRoar, 0.3F, 1.4F);
    }
    chief.dustIn -= ctx.resource<const scene::Time>().deltaSeconds();
    if (chief.dustIn <= 0.0F && !locked) {
        chief.dustIn = 0.1F;
        puffAt(state, spot);
    }
}

// The chief comes up where it stopped: whoever is on the spot is hurt and thrown back, the ground shakes.
void burst(ecs::SystemContext& ctx, GameState& state, const Art& art, ecs::Entity owner, const Chief& chief,
           const scene::TilemapQuery& query, const scene::TilemapLayer& walls, Vec2 bearerFeet) {
    const Vec2 spot = footing(chief.ground, kChiefFeet);
    if (burstHits(spot, bearerFeet)) {
        hurtBearer(ctx, state, balance::chiefHit(balance::kBurstDamage, state.lords));
        // A dash through the spot is not thrown, as it is not hurt.
        if (state.dash.safe <= 0.0F && !state.autoplay && state.stressEnemies == 0) {
            if (auto* player = ctx.tryGet<scene::Transform>(state.player)) {
                player->setPosition2D(walk(query, walls, player->position2D(), burstKnock(spot, bearerFeet),
                                           kBearerWidth, kFeet, true));
            }
        }
    }
    growMark(ctx,
             mark(ctx, owner, 0.3F, art.ring, spot, Vec2{balance::kBurstRadius * 2.3F},
                  {.r = 0.8F, .g = 0.6F, .b = 0.4F, .a = 1.0F}),
             0.2F, 0.28F);
    for (int i = 0; i < 12; ++i) {
        const f32 angle = 6.2831853F * static_cast<f32>(i) / 12.0F;
        puffAt(state, spot + (Vec2{std::cos(angle), std::sin(angle) * 0.7F} * balance::kBurstRadius));
    }
    state.shakeRequest += 0.8F;
    state.hitStopRequest = std::max(state.hitStopRequest, 0.07F);
    addRipple(state.ripples, spot, balance::kChiefRipple);
    playSound(ctx, state, art.blast, 0.7F, 0.8F);
    playSound(ctx, state, art.epicBass, 0.5F);
}

// The chief's clones, round it, each starting the move it just warned of (#516): the same warning on the
// ground and the same move, but they hurt nobody and a hit undoes them. They stand on free ground.
void makeClones(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island,
                const scene::TilemapQuery& query, const scene::TilemapLayer& walls, ecs::Entity owner,
                const Chief& chief, Vec2 bearerFeet) {
    // The demo's first chief makes them too, so that a short run shows them.
    const u32 number =
        state.autoplay ? std::max(chief.mind.number, balance::kCloneFromChief) : chief.mind.number;
    const u32 count = cloneCount(number, chief.mind.raging);
    for (u32 i = 0; i < count && state.enemies < kMaxEnemies; ++i) {
        const Vec2 spot = landingSpot(
            chief.ground, cloneSpot(chief.ground, i, count), balance::kCloneRing * 2.0F,
            [&](Vec2 at) { return canStand(island, at, balance::kChiefWidth, kChiefFeet, kLandingSlack); });
        if (spot == chief.ground) {
            continue; // no free ground near: no clone
        }
        const ecs::Entity decoy = spawnEnemy(ctx, state, art, spot, EnemyKind::Decoy);
        Chief copy{.mind = chief.mind, .ground = spot, .of = owner};
        warn(ctx, state, art, island, decoy, copy, query, walls, bearerFeet, false);
        ctx.commands().add<Chief>(decoy, copy);
    }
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
    const Island& island = ctx.resource<const Island>();
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (player == nullptr) {
        return;
    }
    const Vec2 bearerFeet = footing(player->position2D(), kFeet);
    const Art& art = ctx.resource<const Art>();
    hazards(ctx, state, art, island, bearerFeet, dt);
    // A chief that has just come gets its mind.
    for (const auto& [entity, transform, enemy] : ctx.view<const scene::Transform, const Enemy>()) {
        if (enemy.kind == EnemyKind::Lord && ctx.tryGet<const Chief>(entity) == nullptr) {
            ctx.commands().add<Chief>(
                entity, Chief{.mind = {.number = state.lords}, .ground = transform.position2D()});
        }
    }
    const scene::Tilemap* map = ctx.tryGet<const scene::Tilemap>(island.map);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    if (walls == nullptr) {
        return;
    }
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    for (auto [entity, transform, enemy, chief, sprite, animation, collider] :
         ctx.view<scene::Transform, Enemy, Chief, scene::SpriteRenderer, scene::SpriteAnimation,
                  scene::Collider>()) {
        // A clone of a chief (#516) goes when its chief does, at its time, or when its move is over.
        const bool decoy = chief.of != ecs::Entity{};
        if (decoy) {
            chief.age += dt;
            const Enemy* real = ctx.tryGet<const Enemy>(chief.of);
            if (real == nullptr || real->health <= 0.0F || cloneExpired(chief.age)) {
                letGo(ctx, chief);
                vanishDecoy(ctx, state, art, entity, enemy, transform.position2D());
                continue;
            }
        } else {
            state.chiefRaging = state.chiefRaging || chief.mind.raging;
            sprite.tint = chief.mind.raging ? kRage : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        }
        if (enemy.pace == 0.0F) {
            continue; // frozen: its move waits
        }
        if (!enemy.held) {
            chief.ground = transform.position2D(); // walking is the crowd's business
        } else if (!island.raised.empty() &&
                   !(chief.mind.move == ChiefMove::Slam && chief.mind.stage == ChiefStage::Act)) {
            // Out of a wall that rose under it mid-move; a chief in the air has none under it.
            chief.ground = pushedOut(query, *walls, chief.ground, balance::kChiefWidth, kChiefFeet);
        }
        const Vec2 feet = footing(chief.ground, kChiefFeet);
        const ChiefStep step =
            tickChief(chief.mind, dt, length(bearerFeet - feet), enemy.health / enemy.maxHealth,
                      !decoy && state.lastWeather != Weather::Clear);
        if (decoy) {
            enemy.facing = bearerFeet.x < feet.x ? Facing::Left : Facing::Right;
        }
        if (step.enraged) {
            enrage(ctx, state, art, enemy, chief.ground);
        }
        if (step.warned) {
            enemy.held = true;
            enemy.velocity = {};
            warn(ctx, state, art, island, entity, chief, query, *walls, bearerFeet);
            if (chief.mind.move == ChiefMove::Burrow) {
                // It sinks: nothing can hurt it, and no arrow stops in it, until it comes up.
                enemy.buried = true;
                collider.layer = 0;
                chief.locked = false;
            }
            enemy.facing = bearerFeet.x < feet.x ? Facing::Left : Facing::Right;
            // Some charges and leaps come with false copies of the chief (#516).
            if ((chief.mind.move == ChiefMove::Charge || chief.mind.move == ChiefMove::Slam) &&
                cloneDue(chief.mind.made)) {
                makeClones(ctx, state, art, island, query, *walls, entity, chief, bearerFeet);
            }
        }
        if (chief.mind.raging && !decoy) {
            chief.fumeIn -= dt;
            if (chief.fumeIn <= 0.0F) {
                chief.fumeIn = 0.35F;
                puffAt(state, feet);
            }
        }
        if (step.acted && chief.mind.move == ChiefMove::Signature) {
            release(ctx, state, art, chief, feet);
        }
        if (step.acted && chief.mind.move == ChiefMove::Burrow) {
            sprite.visible = false;
            playSound(ctx, state, art.blast, 0.4F, 0.7F);
        }
        const bool landed = step.finished && chief.mind.move == ChiefMove::Slam;
        if (enemy.held && (chief.mind.stage == ChiefStage::Act || step.finished)) {
            Vec2 to = chief.ground;
            if (chief.mind.move == ChiefMove::Charge && !step.finished) {
                // Cold does not shorten it: the lane on the ground said how far it goes.
                to = chief.ground + (chief.aim * (balance::kChargeSpeed * dt));
            } else if (chief.mind.move == ChiefMove::Slam) {
                const f32 along = step.finished ? 1.0F : leapAlong(chief.mind.left);
                to = chief.from + ((chief.aim - chief.from) * along);
            } else if (chief.mind.move == ChiefMove::Burrow && !step.finished) {
                to = chief.ground + burrowStep(feet, bearerFeet, dt, burrowLocked(chief.mind.left));
            }
            const bool leaping = chief.mind.move == ChiefMove::Slam;
            if (leaping) {
                // Over walls, trees and props: it only has to come down on free ground, which the warning
                // chose; one that was walled up while it flew gets the nearest free ground instead.
                chief.ground = to;
                if (step.finished &&
                    !canStand(island, chief.ground, balance::kChiefWidth, kChiefFeet, kLandingSlack)) {
                    chief.ground = landingSpot(chief.ground, chief.ground, balance::kLeapReach, [&](Vec2 at) {
                        return canStand(island, at, balance::kChiefWidth, kChiefFeet, kLandingSlack);
                    });
                }
            } else {
                chief.ground =
                    walk(query, *walls, chief.ground, to - chief.ground, balance::kChiefWidth, kChiefFeet);
            }
            const f32 along = leapAlong(chief.mind.left);
            const f32 up = leaping && !step.finished ? leapHeight(along) : 0.0F;
            transform.setPosition2D(chief.ground + Vec2{0.0F, up});
            sprite.sortDepth = -(chief.ground.y - kChiefFeet);
            if (leaping && !step.finished) {
                castShadow(ctx, art, entity, chief, up);
            } else if (chief.mind.move == ChiefMove::Burrow && !step.finished) {
                turnDirt(ctx, state, art, entity, chief);
            }
            // In the air it is over the wall, not in it.
            if (state.autoplay && !(leaping && !step.finished)) {
                checkGround(state, canStand(island, chief.ground, balance::kChiefWidth, kChiefFeet, -0.01F));
            }
            if (chief.mind.move == ChiefMove::Charge && !step.finished) {
                if (!decoy && length(bearerFeet - footing(chief.ground, kChiefFeet)) < balance::kChargeHit) {
                    hurtBearer(ctx, state, balance::chiefHit(balance::kChargeDamage, state.lords));
                }
                puffAt(state, footing(chief.ground, kChiefFeet));
            }
        }
        if (landed) {
            slam(ctx, state, art, entity, chief, bearerFeet);
        }
        if (step.finished) {
            letGo(ctx, chief);
        }
        if (decoy && step.finished) {
            vanishDecoy(ctx, state, art, entity, enemy, transform.position2D());
            continue;
        }
        if (step.finished && chief.mind.move == ChiefMove::Burrow) {
            // Up on free ground, hittable again.
            if (!canStand(island, chief.ground, balance::kChiefWidth, kChiefFeet, kLandingSlack)) {
                chief.ground = landingSpot(chief.ground, chief.ground, balance::kLeapReach, [&](Vec2 at) {
                    return canStand(island, at, balance::kChiefWidth, kChiefFeet, kLandingSlack);
                });
                transform.setPosition2D(chief.ground);
            }
            enemy.buried = false;
            collider.layer = kEnemyLayer;
            sprite.visible = true;
            chief.locked = false;
            burst(ctx, state, art, entity, chief, query, *walls, bearerFeet);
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
                .r = 1.0F, .g = 0.85F, .b = 0.2F, .a = 0.22F + (0.2F * std::sin(chief.mind.left * 28.0F))};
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
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Tilemap>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::SpriteAnimation>()
        .writes<scene::Collider>()
        .writes<Enemy>()
        .writes<Chief>()
        .writes<ChiefMark>()
        .writes<ChiefHazard>()
        .after("lantern_hit_looks")
        .before("lantern_feel");
}

void clearChiefs(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, each] : world.view<const ChiefMark>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, each] : world.view<const ChiefHazard>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
