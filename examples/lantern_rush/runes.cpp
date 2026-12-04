// The rune sites (#494): stones about the island that raise a card already held, for waiting by one. The
// numbers and where one may stand are in runes.hpp.

#include "runes.hpp"

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace lantern {

/// What belongs to a stone on the ground: the circle to wait in, and its filling.
struct RuneHalo {
    teserra::ecs::Entity rune{};
    bool filling = false;
};

/// The cells the island lets the bearer walk to from where it starts, found once.
struct RuneGround {
    std::vector<bool> reached;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::RuneHalo, "LanternRuneHalo");
TESERRA_COMPONENT(lantern::RuneGround, "LanternRuneGround");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
using teserra::Color;
using teserra::f32;
using teserra::IVec2;
using teserra::u32;
using teserra::Vec2;
using teserra::math::length;

namespace {

constexpr Color kRuneLight{.r = 0.35F, .g = 0.8F, .b = 1.0F, .a = 1.0F};
/// The stone stands this far above the middle of its circle.
constexpr Vec2 kStoneUp{0.0F, 0.45F};
/// The demo's first visit and the seconds between its visits.
constexpr f32 kDemoVisitEvery = 40.0F;

// A spot for a stone: room around it, away from the bearer and from the other stones.
std::optional<Vec2> site(GameState& state, const Island& island, const std::vector<bool>& reached,
                         Vec2 bearer, const std::vector<Vec2>& others) {
    const auto width = static_cast<int>(island.walk.width());
    const auto height = static_cast<int>(island.walk.height());
    for (int tries = 0; tries < 200; ++tries) {
        const int x = static_cast<int>(state.random() * static_cast<f32>(width));
        const int y = static_cast<int>(state.random() * static_cast<f32>(height));
        if (!roomForRune(reached, width, height, x, y)) {
            continue;
        }
        const Vec2 at{static_cast<f32>(x) + 0.5F, static_cast<f32>(y) + 0.5F};
        const f32 away = length(at - bearer);
        const auto crowds = [&](Vec2 other) { return length(other - at) < balance::kRuneApart; };
        if (away >= balance::kRuneNear && away <= balance::kRuneFar && std::ranges::none_of(others, crowds)) {
            return at;
        }
    }
    return std::nullopt;
}

void spawnRune(ecs::SystemContext& ctx, const Art& art, Vec2 spot) {
    ecs::Commands& commands = ctx.commands();
    const ecs::Entity stone = commands.create();
    commands.add<scene::Transform>(stone, scene::Transform{.position = {spot + kStoneUp, 0.0F}});
    commands.add<scene::SpriteRenderer>(stone, scene::SpriteRenderer{.texture = art.rune,
                                                                     .size = Vec2{1.3F},
                                                                     .emissive = true,
                                                                     .layer = layer::kActor,
                                                                     .sortDepth = -spot.y});
    addNightLight(commands, stone, 3.0F, kRuneLight, 0.8F);
    commands.add<Rune>(stone, Rune{.spot = spot});
    for (const bool filling : {false, true}) {
        const ecs::Entity halo = commands.create();
        commands.add<scene::Transform>(halo, scene::Transform{.position = {spot, 0.0F}});
        Color tint = kRuneLight;
        tint.a = filling ? 0.5F : 0.65F;
        commands.add<scene::SpriteRenderer>(halo,
                                            scene::SpriteRenderer{.texture = filling ? art.glow : art.ring,
                                                                  .size = Vec2{balance::kRuneRadius * 2.0F},
                                                                  .tint = tint,
                                                                  .emissive = true,
                                                                  .layer = layer::kRing});
        commands.add<RuneHalo>(halo, RuneHalo{.rune = stone, .filling = filling});
    }
}

bool holdsCards(const GameState& state) {
    return std::ranges::any_of(state.upgradeLevels, [](u32 level) { return level > 0; });
}

void runes(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.stressEnemies > 0) {
        return;
    }
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (player == nullptr) {
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const Vec2 bearer = footing(player->position2D(), kFeet);
    const Island& island = ctx.resource<const Island>();
    const Art& art = ctx.resource<const Art>();
    RuneGround& ground = ctx.resource<RuneGround>();
    if (ground.reached.empty()) {
        const IVec2 start = island.walk.cellAt(footing(island.spawn, kFeet));
        ground.reached =
            reachableCells(static_cast<int>(island.walk.width()), static_cast<int>(island.walk.height()),
                           start.x, start.y, [&](int x, int y) { return island.walk.blocked({x, y}); });
    }
    std::vector<Vec2> spots;
    for (const auto& [entity, rune] : ctx.view<const Rune>()) {
        spots.push_back(rune.spot);
    }
    if (spots.size() < balance::kRunes) {
        // One a frame, each seeing those before it.
        if (const std::optional<Vec2> at = site(state, island, ground.reached, bearer, spots)) {
            spawnRune(ctx, art, *at);
        }
    }
    bool answered = false;
    std::optional<Vec2> nearest;
    bool goalLit = false;
    for (auto [entity, transform, sprite, rune] : ctx.view<scene::Transform, scene::SpriteRenderer, Rune>()) {
        if (rune.rest > 0.0F) {
            rune.rest -= dt;
            if (rune.rest <= 0.0F) {
                // It lights again somewhere else.
                if (const std::optional<Vec2> at = site(state, island, ground.reached, bearer, spots)) {
                    rune.spot = *at;
                    transform.setPosition2D(*at + kStoneUp);
                    sprite.sortDepth = -at->y;
                    rune.rest = 0.0F;
                } else {
                    rune.rest = 0.5F; // no room now: soon again
                }
            }
        }
        const bool lit = rune.rest <= 0.0F;
        sprite.texture = lit ? art.rune : art.runeDark;
        if (!lit) {
            rune.charge = 0.0F;
            continue;
        }
        if (!nearest || length(rune.spot - bearer) < length(*nearest - bearer)) {
            nearest = rune.spot;
        }
        goalLit = goalLit || (state.runeGoal && length(*state.runeGoal - rune.spot) < 0.1F);
        // Nothing to raise, nothing happens.
        const bool waited =
            !answered && length(rune.spot - bearer) < balance::kRuneRadius && holdsCards(state);
        rune.charge = waited ? rune.charge + dt : std::max(0.0F, rune.charge - dt);
        if (rune.charge < balance::kRuneSeconds) {
            continue;
        }
        answered = true;
        rune.charge = 0.0F;
        rune.rest = balance::kRuneRestSeconds;
        sprite.texture = art.runeDark;
    }
    for (auto [entity, transform, sprite, halo] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const RuneHalo>()) {
        const Rune* rune = ctx.tryGet<const Rune>(halo.rune);
        sprite.visible = rune != nullptr && rune->rest <= 0.0F && (!halo.filling || rune->charge > 0.0F);
        if (rune == nullptr) {
            continue;
        }
        transform.setPosition2D(rune->spot);
        if (halo.filling) {
            const f32 share = std::min(1.0F, rune->charge / balance::kRuneSeconds);
            transform.scale = {share, share, 1.0F};
        }
    }
    // The demo walks to a stone now and then and waits there, to show them.
    if (state.autoplay) {
        if (state.runeGoal && (!goalLit || answered)) {
            state.runeGoal.reset();
        }
        if (!state.runeGoal && nearest && state.seconds >= state.nextRuneVisit) {
            state.runeGoal = nearest;
            state.nextRuneVisit = state.seconds + kDemoVisitEvery;
        }
    }
    if (answered) {
        announce(ctx, state, player->position2D(), "The rune answers!");
        state.shakeRequest += 0.25F;
        if (state.autoplay) {
            TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush event: a rune answers at {:.0f} s",
                             state.seconds);
        }
        deal(ctx, state, Deal::Rune);
    }
}

} // namespace

void addRunes(scene::Scene& level) {
    level.world().insertResource<RuneGround>();
    level.systems()
        .add(ecs::Phase::Update, "lantern_runes", runes)
        .writesResource<GameState>()
        .writesResource<RuneGround>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<teserra::audio::Audio>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<Rune>()
        .reads<RuneHalo>()
        .after("lantern_collect_sparks");
}

void clearRunes(ecs::World& world) {
    std::vector<ecs::Entity> doomed;
    for (const auto& [entity, rune] : world.view<const Rune>()) {
        doomed.push_back(entity);
    }
    for (const auto& [entity, halo] : world.view<const RuneHalo>()) {
        doomed.push_back(entity);
    }
    for (const ecs::Entity entity : doomed) {
        world.destroy(entity);
    }
}

} // namespace lantern
