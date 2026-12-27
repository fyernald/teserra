// The island's omens (#498): a ring of goblins that closes in, a stampede that crosses, a treasure goblin
// that flees with a hoard. A banner names each. The rules are in omens.hpp.

#include "omens.hpp"

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::f32;
using teserra::u32;
using teserra::Vec2;

namespace {

constexpr f32 kBannerSeconds = 3.0F;
constexpr Color kGoldWash{.r = 1.0F, .g = 0.78F, .b = 0.1F, .a = 0.6F};

void raiseBanner(GameState& state, std::string_view words) {
    state.banner = words;
    state.bannerLeft = kBannerSeconds;
}

void closeRing(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island, Vec2 bearer) {
    const u32 wanted = balance::kRingGoblins + std::min(state.level, balance::kRingGoblins);
    u32 made = 0;
    for (u32 i = 0; i < wanted && state.enemies < kMaxEnemies; ++i) {
        const Vec2 at = ringSpot(bearer, i, wanted, balance::kRingRadius);
        if (canSpawnKind(island, at, EnemyKind::Shade) &&
            !spawnEnemy(ctx, state, art, at, EnemyKind::Shade).isNull()) {
            ++made;
        }
    }
    raiseBanner(state, "A ring closes in!");
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush omen: a ring of {} at {:.0f} s", made,
                         state.seconds);
    }
}

void stampede(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island, Vec2 bearer) {
    const Vec2 way{state.random() < 0.5F ? -1.0F : 1.0F, 0.0F};
    u32 made = 0;
    for (u32 i = 0; i < balance::kStampedeGoblins && state.enemies < kMaxEnemies; ++i) {
        const Vec2 at = stampedeSpot(bearer, way, i);
        if (canSpawnKind(island, at, EnemyKind::Wisp)) {
            const ecs::Entity runner = spawnEnemy(ctx, state, art, at, EnemyKind::Wisp);
            if (runner.isNull()) {
                break;
            }
            ctx.commands().add<Bolting>(
                runner,
                Bolting{.way = way, .left = balance::kStampedeSeconds, .speed = balance::kStampedeSpeed});
            ++made;
        }
    }
    raiseBanner(state, "Stampede!");
    playSound(ctx, state, art.lordRoar, 0.5F, 1.2F);
    state.shakeRequest += 0.4F;
    if (state.autoplay) {
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush omen: a stampede of {} at {:.0f} s", made,
                         state.seconds);
    }
}

// The treasure goblin, a few steps from the bearer so that it is seen; false if no ground there is free.
bool sendTreasure(ecs::SystemContext& ctx, GameState& state, const Art& art, const Island& island,
                  Vec2 bearer) {
    const auto first = static_cast<u32>(state.random() * 8.0F);
    for (u32 i = 0; i < 8; ++i) {
        const Vec2 at = ringSpot(bearer, first + i, 8, 5.0F);
        if (!canSpawnKind(island, at, EnemyKind::Shade)) {
            continue;
        }
        state.treasure = spawnEnemy(ctx, state, art, at, EnemyKind::Shade, balance::kTreasureToughness);
        if (state.treasure.isNull()) {
            return false;
        }
        ctx.commands().add<Bolting>(
            state.treasure,
            Bolting{.left = balance::kTreasureSeconds, .speed = balance::kTreasureSpeed, .treasure = true});
        addNightLight(ctx.commands(), state.treasure, 3.0F, kGoldWash, 1.0F);
        raiseBanner(state, "A treasure goblin! Catch it!");
        playSound(ctx, state, art.chestOpen);
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush omen: a treasure goblin at {:.0f} s",
                             state.seconds);
        }
        return true;
    }
    return false;
}

void omens(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.stressEnemies > 0) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    state.bannerLeft = std::max(0.0F, state.bannerLeft - dt);
    const Art& art = ctx.resource<const Art>();
    const Island& island = ctx.resource<const Island>();
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (player == nullptr) {
        return;
    }
    const Vec2 bearer = player->position2D();
    ecs::Commands& commands = ctx.commands();
    u32 bolting = 0;
    state.chaseGoal.reset();
    for (auto [entity, transform, enemy, bolt] : ctx.view<const scene::Transform, Enemy, Bolting>()) {
        if (enemy.health <= 0.0F) {
            continue; // fallen: it goes this frame
        }
        ++bolting;
        bolt.left -= dt;
        const Vec2 at = transform.position2D();
        if (!bolt.treasure) {
            if (bolt.left <= 0.0F) {
                commands.remove<Bolting>(entity); // across: a goblin like the others from now
            }
            continue;
        }
        if (enemy.wash.a == 0.0F) {
            enemy.wash = kGoldWash;
        }
        bolt.way = fleeWay(at, bearer, [&](Vec2 to) { return canSpawnKind(island, to, EnemyKind::Shade); });
        if (state.autoplay) {
            state.chaseGoal = footing(at, kFeet); // the demo gives chase
        }
        bolt.dropIn -= dt;
        if (bolt.dropIn <= 0.0F) {
            bolt.dropIn = balance::kTreasureBagEvery;
            dropGold(ctx, state, art, footing(at, kFeet), balance::kTreasureBagXp);
        }
        if (bolt.left <= 0.0F) {
            // Gone with the rest of its hoard. Nothing may hit it on its way out.
            enemy.health = 0.0F;
            removeEnemy(ctx, entity, enemy);
            --state.enemies;
            state.treasure = {};
            puffAt(state, at);
            raiseBanner(state, "The treasure goblin got away");
            if (state.autoplay) {
                TESERRA_LOG_INFO(teserra::LogCategory::App,
                                 "Lantern Rush omen: the treasure goblin got away at {:.0f} s",
                                 state.seconds);
            }
        }
    }
    state.bolting = bolting;
    if (state.nextOmen < 0.0F) {
        state.nextOmen = state.autoplay ? balance::kDemoOmenFirst : balance::kOmenFirst;
    }
    if (state.seconds < state.nextOmen) {
        return;
    }
    switch (omenAt(state.omens)) {
        case Omen::Ring:
            closeRing(ctx, state, art, island, bearer);
            break;
        case Omen::Stampede:
            stampede(ctx, state, art, island, bearer);
            break;
        case Omen::Treasure:
            if (!sendTreasure(ctx, state, art, island, bearer)) {
                return; // no room here: the next frame tries again
            }
            break;
    }
    ++state.omens;
    state.nextOmen = state.seconds + (state.autoplay ? balance::kDemoOmenEvery : balance::kOmenEvery);
}

} // namespace

void addOmens(scene::Scene& level) {
    level.systems()
        .add(ecs::Phase::Update, "lantern_omens", omens)
        .writesResource<Pools>()
        .writesResource<GameState>()
        .readsResource<Art>()
        .readsResource<Island>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Transform>()
        .writes<Enemy>()
        .writes<Bolting>()
        .after("lantern_spawn_waves")
        .before("lantern_chase");
}

} // namespace lantern
