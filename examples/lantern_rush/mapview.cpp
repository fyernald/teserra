// The map (#495): the island's picture, painted once from its tiles, with the bearer, the chief, the chests,
// the rune stones and the mines on it. Up while Tab (the gamepad's Y) is held, or while the HUD's Map button
// has it pinned; the round goes on. The rules are in mapview.hpp.

#include "mapview.hpp"

#include "gameplay.hpp"
#include "hud.hpp"
#include "runes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace lantern {

/// The map's entities and the part of the island it shows (a world resource).
struct MapView {
    teserra::ecs::Entity root{};
    teserra::ecs::Entity bearer{};
    teserra::ecs::Entity chief{};
    std::array<teserra::ecs::Entity, 8> chests{};
    std::array<teserra::ecs::Entity, balance::kRunes> runes{};
    std::array<teserra::ecs::Entity, 8> mines{};
    Span span{};
    bool logged = false;
};

} // namespace lantern

TESERRA_COMPONENT(lantern::MapView, "LanternMapView");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
namespace platform = teserra::platform;
using teserra::Color;
using teserra::f32;
using teserra::u32;
using teserra::usize;
using teserra::Vec2;

namespace {

/// The tile of the collision layer that is the sea or a pond.
constexpr scene::TileId kWaterTile = 38;
/// The most room the picture takes, in UI units, and the frame around it.
constexpr Vec2 kMapRoom{760.0F, 500.0F};
constexpr f32 kFrame = 14.0F;
constexpr f32 kLegend = 36.0F;
/// Over the HUD, under the menus and the card screens.
constexpr teserra::i16 kMapLayer = 3;
/// The demo opens the map for the last seconds of every stretch this long.
constexpr f32 kDemoEvery = 40.0F;
constexpr f32 kDemoSeconds = 3.0F;
const Color kRestingMine{.r = 0.25F, .g = 0.25F, .b = 0.25F, .a = 1.0F};
const Color kBossChestTint{.r = 1.0F, .g = 0.45F, .b = 0.35F, .a = 1.0F};

ecs::Entity element(scene::Scene& level, ecs::Entity parent, const scene::UiRect& place) {
    const ecs::Entity entity = level.spawn();
    level.add<scene::UiRect>(entity, place);
    if (!parent.isNull()) {
        scene::setParent(level.world(), entity, parent);
    }
    return entity;
}

ecs::Entity picture(scene::Scene& level, ecs::Entity parent, const scene::UiRect& place,
                    const Art::Image& texture, Color tint = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}) {
    const ecs::Entity entity = element(level, parent, place);
    level.add<scene::SpriteRenderer>(entity, scene::SpriteRenderer{.texture = texture, .tint = tint});
    return entity;
}

// Puts a mark where `at` is, or hides it.
void mark(ecs::SystemContext& ctx, ecs::Entity icon, const std::optional<Vec2>& at, Span span) {
    scene::UiRect* rect = ctx.tryGet<scene::UiRect>(icon);
    if (rect == nullptr) {
        return;
    }
    rect->visible = at.has_value();
    if (at) {
        rect->anchorMin = mapShare(*at, span);
        rect->anchorMax = rect->anchorMin;
    }
}

void showMap(ecs::SystemContext& ctx) {
    const GameState& state = ctx.resource<const GameState>();
    MapView& map = ctx.resource<MapView>();
    scene::UiRect* root = ctx.tryGet<scene::UiRect>(map.root);
    if (root == nullptr) {
        return;
    }
    const auto& input = ctx.resource<const platform::Input>();
    const std::optional<u32> pad = input.firstGamepad();
    const bool held =
        input.isDown(platform::Key::Tab) || (pad && input.isDown(*pad, platform::GamepadButton::North));
    // The demo opens it for a few seconds now and then.
    const bool demo = state.autoplay && std::fmod(state.seconds, kDemoEvery) >= kDemoEvery - kDemoSeconds;
    root->visible = state.phase == RoundPhase::Playing && (held || state.mapPinned || demo);
    if (!root->visible) {
        return;
    }
    if (demo && !map.logged) {
        map.logged = true;
        TESERRA_LOG_INFO(teserra::LogCategory::App, "Lantern Rush: the demo opens the map at {:.0f} s",
                         state.seconds);
    }
    const auto positionOf = [&](ecs::Entity entity) -> std::optional<Vec2> {
        const scene::Transform* transform = ctx.tryGet<const scene::Transform>(entity);
        return transform != nullptr ? std::optional<Vec2>{transform->position2D()} : std::nullopt;
    };
    mark(ctx, map.bearer, positionOf(state.player), map.span);
    mark(ctx, map.chief, state.lord.isNull() ? std::nullopt : positionOf(state.lord), map.span);

    usize used = 0;
    for (const auto& [entity, transform, chest] : ctx.view<const scene::Transform, const Chest>()) {
        if (used == map.chests.size()) {
            break;
        }
        if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(map.chests[used])) {
            sprite->tint = chest.boss ? kBossChestTint : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        }
        mark(ctx, map.chests[used++], transform.position2D(), map.span);
    }
    for (; used < map.chests.size(); ++used) {
        mark(ctx, map.chests[used], std::nullopt, map.span);
    }

    const Art& art = ctx.resource<const Art>();
    used = 0;
    for (const auto& [entity, rune] : ctx.view<const Rune>()) {
        if (used == map.runes.size()) {
            break;
        }
        if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(map.runes[used])) {
            sprite->texture = rune.rest > 0.0F ? art.runeDark : art.rune;
        }
        mark(ctx, map.runes[used++], rune.spot, map.span);
    }
    for (; used < map.runes.size(); ++used) {
        mark(ctx, map.runes[used], std::nullopt, map.span);
    }

    used = 0;
    for (const auto& [entity, shrine] : ctx.view<const Shrine>()) {
        if (used == map.mines.size()) {
            break;
        }
        if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(map.mines[used])) {
            sprite->tint =
                shrine.rest > 0.0F ? kRestingMine : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
        }
        mark(ctx, map.mines[used++], shrine.door, map.span);
    }
    for (; used < map.mines.size(); ++used) {
        mark(ctx, map.mines[used], std::nullopt, map.span);
    }
}

} // namespace

bool buildMapView(teserra::engine::App& app, scene::Scene& level, const Art& art) {
    const Island& island = level.world().resource<Island>();
    const scene::Tilemap* tiles = level.world().tryGet<scene::Tilemap>(island.map);
    const scene::TilemapLayer* collision = tiles != nullptr ? tiles->findLayer("collision") : nullptr;
    if (collision == nullptr) {
        TESERRA_LOG_ERROR(teserra::LogCategory::App, "Lantern Rush: no island to draw a map of");
        return false;
    }
    const scene::TilemapLayer* sand = tiles->findLayer("sand");
    const auto at = [&](int x, int y) {
        if (collision->tile({x, y}) == kWaterTile) {
            return Ground::Water;
        }
        if (island.walk.blocked({x, y})) {
            return Ground::Rock;
        }
        return sand != nullptr && sand->tile({x, y}) != 0 ? Ground::Sand : Ground::Grass;
    };
    MapView map;
    map.span = landSpan(static_cast<int>(island.walk.width()), static_cast<int>(island.walk.height()), at, 3);
    const teserra::UVec2 texels{static_cast<u32>(map.span.width), static_cast<u32>(map.span.height)};
    const Art::Image painted = app.assets().load<teserra::renderer::Texture>("lantern://map", [&] {
        return teserra::renderer::Texture::create(app.device(), texels, paintMap(map.span, at),
                                                  teserra::rhi::Format::Rgba8Srgb, "map");
    });
    if (!painted.isReady()) {
        return false; // the registry logged why
    }
    const f32 scale = std::min(kMapRoom.x / static_cast<f32>(map.span.width),
                               kMapRoom.y / static_cast<f32>(map.span.height));
    const Vec2 size{static_cast<f32>(map.span.width) * scale, static_cast<f32>(map.span.height) * scale};

    scene::UiRect frame = scene::UiRect::anchored({0.5F, 0.5F}, {0.0F, 2.0F},
                                                  size + Vec2{2.0F * kFrame, (2.0F * kFrame) + kLegend});
    frame.layer = kMapLayer;
    frame.visible = false;
    map.root = picture(level, {}, frame, art.white, {.r = 0.03F, .g = 0.02F, .b = 0.015F, .a = 0.88F});
    const ecs::Entity land =
        picture(level, map.root, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -kFrame}, size), painted,
                {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.92F});

    const auto icon = [&](const Art::Image& texture, f32 side) {
        scene::UiRect place = scene::UiRect::anchored({0.5F, 0.5F}, {}, Vec2{side});
        place.visible = false;
        return picture(level, land, place, texture);
    };
    for (ecs::Entity& each : map.mines) {
        each = icon(art.mapMine, 24.0F);
    }
    for (ecs::Entity& each : map.runes) {
        each = icon(art.rune, 28.0F);
    }
    for (ecs::Entity& each : map.chests) {
        each = icon(art.mapChest, 24.0F);
    }
    map.chief = icon(art.mapChief, 30.0F);
    map.bearer = icon(art.mapBearer, 22.0F);

    // What the marks mean, along the bottom.
    struct Entry {
        const Art::Image* texture;
        const char* name;
    };
    const std::array<Entry, 5> legend{{{&art.mapBearer, "You"},
                                       {&art.mapChief, "Chief"},
                                       {&art.mapChest, "Chest"},
                                       {&art.rune, "Rune"},
                                       {&art.mapMine, "Mine"}}};
    for (usize i = 0; i < legend.size(); ++i) {
        const f32 share = (static_cast<f32>(i) + 0.5F) / static_cast<f32>(legend.size());
        const ecs::Entity entry =
            element(level, map.root,
                    scene::UiRect::anchored({share, 0.0F}, {0.0F, kFrame * 0.5F}, {120.0F, kLegend}));
        picture(level, entry, scene::UiRect::anchored({0.0F, 0.5F}, {10.0F, 0.0F}, Vec2{22.0F}),
                *legend[i].texture);
        const ecs::Entity name =
            element(level, entry, scene::UiRect::anchored({0.0F, 0.5F}, {40.0F, 0.0F}, {80.0F, kLegend}));
        level.add<scene::Text>(name, scene::Text{.text = legend[i].name,
                                                 .size = 20.0F,
                                                 .color = {.r = 0.9F, .g = 0.85F, .b = 0.7F, .a = 1.0F},
                                                 .align = scene::TextAlign::Left,
                                                 .pivot = {0.0F, 0.5F}});
    }

    level.world().insertResource<MapView>(map);
    level.systems()
        .add(ecs::Phase::Update, "lantern_map", showMap)
        .readsResource<GameState>()
        .writesResource<MapView>()
        .readsResource<Art>()
        .readsResource<platform::Input>()
        .reads<scene::Transform>()
        .reads<Chest>()
        .reads<Rune>()
        .reads<Shrine>()
        .writes<scene::UiRect>()
        .writes<scene::SpriteRenderer>()
        .after("lantern_screens");
    return true;
}

} // namespace lantern
