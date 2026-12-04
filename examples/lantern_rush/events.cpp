// What the island itself offers (#472): barrels of powder that arrows set off, the gold mines that bless
// whoever holds their door while the horde closes in, and sheep that now and then leave a meal behind.

#include <teserra/scene/tiled.hpp>

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

namespace lantern {

namespace ecs = teserra::ecs;
using teserra::f32;
using teserra::Vec2;

/// A barrel: lit by an arrow or a blast, gone for a while after it burst.
struct Barrel {
    Vec2 at{};
    f32 fuse = -1.0F; ///< seconds until it bursts, negative while nothing lit it
    f32 gone = 0.0F;  ///< seconds until it stands again
};

/// A mine: ready, filling while the bearer holds its door, or resting.
struct Shrine {
    Vec2 door{};
    f32 charge = 0.0F;
    f32 rest = 0.0F;
};

/// The circle at a mine's door: its outline, or the part that fills.
struct Halo {
    ecs::Entity shrine{};
    bool filling = false;
};

struct Sheep {
    Vec2 heading{};
    f32 seconds = 0.0F; ///< until it thinks of something else
    bool walking = false;
};

/// Scratch lists, and when the next sheep leaves something (a world resource).
struct Happenings {
    std::vector<Vec2> arrows;
    std::vector<Vec2> bursts;
    std::vector<Vec2> sheep;
    std::vector<ecs::Entity> near;
    f32 gift = balance::kSheepGiftSeconds;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Barrel, "LanternBarrel");
TESERRA_COMPONENT(lantern::Shrine, "LanternShrine");
TESERRA_COMPONENT(lantern::Halo, "LanternHalo");
TESERRA_COMPONENT(lantern::Sheep, "LanternSheep");
TESERRA_COMPONENT(lantern::Happenings, "LanternHappenings");

namespace lantern {

namespace scene = teserra::scene;
namespace renderer = teserra::renderer;
using namespace teserra::prelude;

namespace {

/// Only what is this near the bearer acts: barrels listen for arrows and sheep wander.
constexpr f32 kAwake = 18.0F;
constexpr f32 kArrowReach = 0.55F;
constexpr f32 kFuseSeconds = 0.12F;
/// How far below its middle a mine's door is, and how near to it counts as standing there.
constexpr f32 kDoorBelow = 1.7F;
constexpr f32 kDoorRadius = 1.4F;
constexpr f32 kSheepStroll = 1.1F;
constexpr f32 kSheepFlee = 2.6F;
constexpr f32 kSheepShy = 1.3F;
constexpr f32 kSheepWidth = 0.5F;
constexpr f32 kSheepFeet = 0.15F;

const Color kShrineGold{.r = 1.0F, .g = 0.75F, .b = 0.1F, .a = 0.8F};

void burst(ecs::SystemContext& ctx, GameState& state, Happenings& happenings, const Art& art, Vec2 at) {
    ++state.barrelsBlown;
    if (state.autoplay) {
        TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush event: a barrel burst");
    }
    spawnRemains(ctx, state, art.boom, at + Vec2{0.0F, 0.2F}, 1.4F, layer::kBurst);
    playSound(ctx, state, art.blast);
    state.shakeRequest += 0.3F;
    happenings.near.clear();
    scene::queryRadius(ctx.resource<const scene::CollisionState>(), at, balance::kBarrelRadius, kEnemyLayer,
                       happenings.near);
    const f32 damage = balance::barrelDamage(state.seconds);
    for (const ecs::Entity target : happenings.near) {
        Enemy* enemy = ctx.tryGet<Enemy>(target);
        const scene::Transform* where = ctx.tryGet<const scene::Transform>(target);
        if (enemy != nullptr && where != nullptr && enemy->health > 0.0F) {
            damageEnemy(ctx, state, art, target, *enemy,
                        {.damage = damage, .away = where->position2D() - at});
        }
    }
    // It does not care whose side anyone is on.
    const scene::Transform* bearer = ctx.tryGet<const scene::Transform>(state.player);
    if (bearer != nullptr && teserra::math::length(bearer->position2D() - at) < balance::kBarrelSelfRadius) {
        hurtBearer(ctx, state, balance::kBarrelSelfDamage);
    }
}

void barrels(ecs::SystemContext& ctx, GameState& state, Happenings& happenings, const Art& art, Vec2 bearer,
             f32 dt) {
    happenings.arrows.clear();
    for (const auto& [entity, transform, bolt] : ctx.view<const scene::Transform, const Bolt>()) {
        happenings.arrows.push_back(transform.position2D());
    }
    happenings.bursts.clear();
    for (auto [entity, barrel, sprite] : ctx.view<Barrel, scene::SpriteRenderer>()) {
        if (barrel.gone > 0.0F) {
            // It stands again once nobody is looking.
            barrel.gone = std::max(0.0F, barrel.gone - dt);
            sprite.visible = barrel.gone <= 0.0F && teserra::math::length(barrel.at - bearer) > kAwake;
            if (barrel.gone <= 0.0F && !sprite.visible) {
                barrel.gone = 1.0F;
            }
            continue;
        }
        if (teserra::math::length(barrel.at - bearer) > kAwake) {
            continue;
        }
        const auto hit = [&](Vec2 arrow) { return teserra::math::length(arrow - barrel.at) < kArrowReach; };
        if (barrel.fuse < 0.0F && std::ranges::any_of(happenings.arrows, hit)) {
            barrel.fuse = kFuseSeconds;
        }
        if (barrel.fuse < 0.0F) {
            continue;
        }
        barrel.fuse -= dt;
        sprite.flash = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.8F};
        if (barrel.fuse <= 0.0F) {
            barrel.fuse = -1.0F;
            barrel.gone = balance::kBarrelSeconds;
            sprite.visible = false;
            sprite.flash.a = 0.0F;
            happenings.bursts.push_back(barrel.at);
        }
    }
    // After the pass, so one that bursts lights its neighbors, however they are ordered.
    for (const Vec2 at : happenings.bursts) {
        burst(ctx, state, happenings, art, at);
        for (auto [entity, barrel] : ctx.view<Barrel>()) {
            if (barrel.gone <= 0.0F && barrel.fuse < 0.0F &&
                teserra::math::length(barrel.at - at) < balance::kBarrelRadius) {
                barrel.fuse = kFuseSeconds;
            }
        }
    }
}

void shrines(ecs::SystemContext& ctx, GameState& state, const Art& art, Vec2 bearer, f32 dt) {
    const renderer::SpriteSheet& sheet = art.world.get();
    const std::optional<teserra::usize> dark = sheet.find("mine_00");
    const std::optional<teserra::usize> lit = sheet.find("mine_lit_00");
    state.shrineCharging = false;
    state.shrineAt.reset();
    f32 nearest = kAwake * 2.0F;
    for (auto [entity, shrine, sprite] : ctx.view<Shrine, scene::SpriteRenderer>()) {
        shrine.rest = std::max(0.0F, shrine.rest - dt);
        const bool ready = shrine.rest <= 0.0F;
        if (dark && lit) {
            sprite.uv = sheet.uv(ready ? *lit : *dark);
        }
        const f32 away = teserra::math::length(shrine.door - bearer);
        if (ready && away < nearest) {
            nearest = away;
            state.shrineAt = shrine.door;
        }
        if (!ready || away > kDoorRadius) {
            shrine.charge = std::max(0.0F, shrine.charge - dt);
            continue;
        }
        state.shrineCharging = true;
        shrine.charge += dt;
        if (shrine.charge < balance::kShrineSeconds) {
            continue;
        }
        shrine.charge = 0.0F;
        shrine.rest = balance::kShrineRestSeconds;
        state.shrineCharging = false;
        state.buffs.take(Item::Bracelet);
        state.buffs.take(Item::Boots);
        state.buffs.take(Item::Quiver);
        ++state.blessings;
        if (state.autoplay) {
            TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush event: a mine's blessing");
        }
        announce(ctx, state, bearer, "The mine's blessing!");
        playSound(ctx, state, art.rareOffer);
        state.shakeRequest += 0.3F;
    }
    for (auto [entity, transform, sprite, halo] :
         ctx.view<scene::Transform, scene::SpriteRenderer, const Halo>()) {
        const Shrine* shrine = ctx.tryGet<const Shrine>(halo.shrine);
        sprite.visible =
            shrine != nullptr && shrine->rest <= 0.0F && (!halo.filling || shrine->charge > 0.0F);
        if (sprite.visible && halo.filling) {
            const f32 share = std::min(1.0F, shrine->charge / balance::kShrineSeconds);
            transform.scale = {share, share, 1.0F};
        }
    }
}

void sheep(ecs::SystemContext& ctx, GameState& state, Happenings& happenings, const Art& art, Vec2 bearer,
           f32 dt) {
    const Island& island = ctx.resource<const Island>();
    const scene::Tilemap* map =
        island.map == ecs::Entity{} ? nullptr : ctx.tryGet<const scene::Tilemap>(island.map);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("collision") : nullptr;
    if (walls == nullptr) {
        return;
    }
    const scene::TilemapQuery query(*map, teserra::Mat4{1.0F});
    happenings.sheep.clear();
    for (auto [entity, transform, sprite, animation, one] :
         ctx.view<scene::Transform, scene::SpriteRenderer, scene::SpriteAnimation, Sheep>()) {
        const Vec2 at = transform.position2D();
        const Vec2 from = at - bearer;
        const f32 away = teserra::math::length(from);
        if (away > kAwake) {
            continue;
        }
        if (away < 10.0F) {
            happenings.sheep.push_back(at);
        }
        one.seconds -= dt;
        const bool shy = away < kSheepShy && away > 1.0e-3F;
        if (shy) {
            one.heading = from / away;
            one.walking = true;
            one.seconds = 0.7F;
        } else if (one.seconds <= 0.0F) {
            // Mostly standing about; now and then a few hops somewhere.
            one.walking = !one.walking && state.random() < 0.6F;
            const f32 angle = state.random() * 6.2831853F;
            one.heading = {std::cos(angle), std::sin(angle)};
            one.seconds = one.walking ? 0.8F + state.random() : 1.5F + (state.random() * 2.5F);
        }
        const Art::Clip& clip = one.walking ? art.sheepBounce : art.sheepIdle;
        if (animation.clip != clip) {
            animation.clip = clip;
            animation.play();
        }
        if (!one.walking) {
            continue;
        }
        const Vec2 step = one.heading * ((shy ? kSheepFlee : kSheepStroll) * dt);
        const Vec2 next = walk(query, *walls, at, step, kSheepWidth, kSheepFeet);
        transform.setPosition2D(next);
        transform.scale.x = one.heading.x < 0.0F ? -1.0F : 1.0F;
        sprite.sortDepth = -(next.y - kSheepFeet);
    }
    happenings.gift -= dt;
    if (happenings.gift <= 0.0F && !happenings.sheep.empty()) {
        const auto which = static_cast<usize>(state.random() * static_cast<f32>(happenings.sheep.size()));
        if (leaveItem(ctx, state, art, Item::Meat,
                      happenings.sheep[std::min(which, happenings.sheep.size() - 1)])) {
            happenings.gift = balance::kSheepGiftSeconds;
            ++state.sheepGifts;
            if (state.autoplay) {
                TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush event: a sheep left a meal");
            }
        }
    }
}

void happen(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    if (state.phase != RoundPhase::Playing || state.stressEnemies > 0) {
        return;
    }
    Happenings& happenings = ctx.resource<Happenings>();
    const Art& art = ctx.resource<const Art>();
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    const scene::Transform* transform = ctx.tryGet<const scene::Transform>(state.player);
    const Vec2 bearer = transform != nullptr ? transform->position2D() : Vec2{};
    barrels(ctx, state, happenings, art, bearer, dt);
    shrines(ctx, state, art, bearer, dt);
    sheep(ctx, state, happenings, art, bearer, dt);
}

} // namespace

void addEvents(scene::Scene& level, const Art& art) {
    level.world().insertResource<Happenings>();
    const teserra::assets::TiledMap& map = art.map.get();
    const renderer::SpriteSheet& sheet = art.world.get();
    const teserra::assets::TiledObjectLayer* objects = map.findObjectLayer("props");
    if (objects == nullptr) {
        return;
    }
    const auto spriteOf = [&](std::string_view region, const teserra::assets::TiledObject& object, Vec2 at,
                              f32 base) {
        const std::optional<teserra::usize> found = sheet.find(std::format("{}_00", region));
        const auto pivot = [&](std::string_view name) {
            return static_cast<f32>(object.properties.getNumber(name).value_or(0.5));
        };
        scene::SpriteRenderer sprite{.pivot = {pivot("pivot_x"), pivot("pivot_y")},
                                     .layer = layer::kActor,
                                     .sortDepth = -(at.y - base)};
        if (found) {
            sprite.texture = sheet.texture();
            sprite.uv = sheet.uv(*found);
            sprite.size = sheet.worldSize(*found);
        }
        return sprite;
    };
    u32 index = 0;
    for (const teserra::assets::TiledObject& object : objects->objects) {
        const bool barrel = object.type == "barrel";
        const bool shrine = object.type == "shrine";
        const bool sheep = object.type == "sheep";
        if (!barrel && !shrine && !sheep) {
            continue;
        }
        const teserra::Aabb bounds = scene::tiledObjectBounds(map, object, kTexelsPerUnit);
        const Vec2 at{(bounds.min.x + bounds.max.x) * 0.5F, (bounds.min.y + bounds.max.y) * 0.5F};
        const ecs::Entity entity = level.spawn();
        level.add<scene::Transform>(entity, scene::Transform{.position = {at, 0.0F}});
        if (barrel) {
            level.add<scene::SpriteRenderer>(entity, spriteOf("barrel", object, at, 0.2F));
            level.add<Barrel>(entity, Barrel{.at = at});
        } else if (shrine) {
            level.add<scene::SpriteRenderer>(entity, spriteOf("mine", object, at, 0.9F));
            const Vec2 door = at - Vec2{0.0F, kDoorBelow};
            level.add<Shrine>(entity, Shrine{.door = door});
            addNightLight(level.world(), entity, 3.5F, kShrineGold, 0.8F);
            for (const bool filling : {false, true}) {
                const ecs::Entity halo = level.spawn();
                level.add<scene::Transform>(halo, scene::Transform{.position = {door, 0.0F}});
                level.add<scene::SpriteRenderer>(
                    halo, scene::SpriteRenderer{.texture = filling ? art.aura : art.ring,
                                                .size = Vec2{kDoorRadius * 2.0F},
                                                .tint = kShrineGold,
                                                .layer = layer::kRing,
                                                .visible = false});
                level.add<Halo>(halo, Halo{.shrine = entity, .filling = filling});
            }
        } else {
            level.add<scene::SpriteRenderer>(entity, spriteOf("sheep_idle", object, at, kSheepFeet));
            // Each starts elsewhere in its clip and its mind.
            level.add<scene::SpriteAnimation>(
                entity,
                scene::SpriteAnimation{.clip = art.sheepIdle, .time = 0.17F * static_cast<f32>(index % 7U)});
            level.add<Sheep>(entity, Sheep{.seconds = 0.3F * static_cast<f32>(index++ % 11U)});
        }
    }

    level.systems()
        .add(ecs::Phase::Update, "lantern_events", happen)
        .writesResource<GameState>()
        .writesResource<Happenings>()
        .readsResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::CollisionState>()
        .readsResource<teserra::audio::Audio>()
        .reads<scene::Tilemap>()
        .reads<Bolt>()
        .reads<Halo>()
        .writes<Enemy>()
        // A goblin that falls to a blast adds its gold to a bag lying there.
        .writes<Spark>()
        .writes<Barrel>()
        .writes<Shrine>()
        .writes<Sheep>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::SpriteAnimation>()
        .after("lantern_hit_enemies");
}

void clearEvents(ecs::World& world) {
    for (auto [entity, barrel, sprite] : world.view<Barrel, scene::SpriteRenderer>()) {
        barrel = Barrel{.at = barrel.at};
        sprite.visible = true;
        sprite.flash.a = 0.0F;
    }
    for (auto [entity, shrine] : world.view<Shrine>()) {
        shrine = Shrine{.door = shrine.door};
    }
    world.resource<Happenings>() = Happenings{};
}

} // namespace lantern
