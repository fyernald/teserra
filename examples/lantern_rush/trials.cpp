// The island's trials (#519): a night that makes goblins bolder and gold richer, and a storm whose lightning
// strikes ahead of the bearer, each strike marked on the ground first. The rules are in trials.hpp.

#include "trials.hpp"

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;

/// A strike of lightning: the mark on the ground until it falls, or a piece of the bolt as it does.
struct Strike {
    teserra::Vec2 at{};
    teserra::f32 time = 0.0F; ///< seconds until it falls, or until the piece is gone
    bool flash = false;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Strike, "LanternStrike");

namespace lantern {

namespace scene = teserra::scene;
using teserra::Color;
using teserra::f32;
using teserra::u32;
using teserra::Vec2;

namespace {

constexpr f32 kBannerSeconds = 3.0F;
constexpr Color kStrikeWarning{.r = 1.0F, .g = 0.9F, .b = 0.25F, .a = 0.9F};
/// How high above its spot a bolt starts, and how many pieces it is drawn in.
constexpr f32 kBoltHeight = 6.0F;
constexpr int kPieces = 6;
constexpr f32 kBoltSeconds = 0.16F;

void raiseBanner(GameState& state, std::string_view words) {
    state.banner = words;
    state.bannerLeft = kBannerSeconds;
}

// The mark of a strike that falls at `at` in kStrikeWarnSeconds.
void markStrike(ecs::SystemContext& ctx, const Art& art, Vec2 at) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity mark = commands.create();
    commands.add<scene::Transform>(mark, scene::Transform{.position = {at, 0.0F}});
    commands.add<scene::SpriteRenderer>(mark,
                                        scene::SpriteRenderer{.texture = art.ring,
                                                              .size = Vec2{balance::kStrikeRadius * 2.0F},
                                                              .tint = kStrikeWarning,
                                                              .emissive = true,
                                                              .layer = layer::kRing});
    commands.add<Strike>(mark, Strike{.at = at, .time = balance::kStrikeWarnSeconds});
}

// The bolt itself, in pieces that go in a moment, and what it does where it lands.
void fall(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 at, Vec2 bearerFeet) {
    ecs::Commands& commands = ctx.commands();
    constexpr f32 kPiece = kBoltHeight / kPieces;
    for (int i = 0; i < kPieces; ++i) {
        const ecs::Entity piece = commands.create();
        scene::Transform transform{
            .position = {at + Vec2{0.0F, (static_cast<f32>(i) + 0.5F) * kPiece}, 0.0F}};
        transform.setRotation2D(1.5707963F);
        commands.add<scene::Transform>(piece, transform);
        commands.add<scene::SpriteRenderer>(
            piece, scene::SpriteRenderer{.texture = art.zap[static_cast<teserra::usize>(i) % art.zap.size()],
                                         .size = Vec2{kPiece, 0.9F},
                                         .emissive = true,
                                         .layer = layer::kBurst});
        commands.add<Strike>(piece, Strike{.at = at, .time = kBoltSeconds, .flash = true});
    }
    puffAt(state, at);
    state.shakeRequest += 0.2F;
    playSound(ctx, state, art.blast, 0.45F, 1.15F);
    if (teserra::math::length(bearerFeet - at) < balance::kStrikeRadius) {
        hurtBearer(ctx, state, balance::kStrikeDamage);
    }
}

void trials(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Art& art = ctx.resource<const Art>();
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (player == nullptr) {
        return;
    }
    const Vec2 bearer = player->position2D();
    const Vec2 bearerFeet = footing(bearer, kFeet);
    // The marks count down and the bolts go; a mark is the strike that is yet to fall.
    for (auto [entity, sprite, strike] : ctx.view<scene::SpriteRenderer, Strike>()) {
        strike.time -= dt;
        if (strike.flash) {
            if (strike.time <= 0.0F) {
                ctx.commands().destroy(entity);
            }
        } else if (strike.time <= 0.0F) {
            fall(ctx, state, art, strike.at, bearerFeet);
            ctx.commands().destroy(entity);
        } else {
            sprite.tint.a = 0.55F + (0.4F * std::sin(strike.time * 30.0F));
        }
    }
    // The demo shows both whatever the sky does; a round keeps them out of a chief's weather.
    const bool skyClear = state.autoplay || state.sky.now == Weather::Clear;
    const bool chiefAlive = !state.autoplay && state.lord != ecs::Entity{};
    if (state.trial) {
        state.trialLeft -= dt;
        if (!trialHolds(state.trialLeft, skyClear, chiefAlive)) {
            state.trial.reset();
            if (state.autoplay) {
                TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush trial: over at {:.0f} s",
                                 state.seconds);
            }
        }
    }
    if (state.nextTrial < 0.0F) {
        state.nextTrial = state.autoplay ? balance::kDemoTrialFirst : balance::kTrialFirst;
    }
    if (trialStarts(state.seconds, state.nextTrial, state.trial.has_value(), skyClear, chiefAlive)) {
        state.trial = trialAt(state.trials++);
        state.trialLeft = state.autoplay ? balance::kDemoTrialSeconds : balance::kTrialSeconds;
        state.nextTrial = state.seconds + (state.autoplay ? balance::kDemoTrialEvery : balance::kTrialEvery);
        state.strikeIn = 1.0F;
        const bool night = *state.trial == Trial::Night;
        raiseBanner(state, night ? "Night: bolder goblins, more gold" : "Storm: lightning ahead of you");
        playSound(ctx, state, art.rareOffer, 0.8F);
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush trial: {} at {:.0f} s",
                             night ? "night" : "storm", state.seconds);
        }
    }
    if (state.trial == Trial::Storm) {
        state.strikeIn -= dt;
        if (state.strikeIn <= 0.0F) {
            state.strikeIn = balance::kStrikeEvery;
            const f32 turn = state.random();
            const f32 far = state.random();
            markStrike(ctx, art, strikeSpot(bearerFeet, state.walkWay, turn, far));
        }
    }
}

} // namespace

void addTrials(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_trials", trials)
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<Strike>()
        .after("lantern_spawn_waves")
        .before("lantern_chase");
}

void clearTrials(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, strike] : world.view<const Strike>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
