#include "arena.hpp"

#include <teserra/scene/tiled.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

namespace lantern {

namespace {

namespace scene = teserra::scene;
namespace assets = teserra::assets;
namespace renderer = teserra::renderer;
using teserra::f32;
using teserra::i32;
using teserra::IVec2;
using teserra::LogCategory;
using teserra::u32;
using teserra::Vec2;

// The height of the box under a character's feet.
constexpr f32 kFootHeight = 0.4F;

f32 numberOf(const assets::TiledObject& object, std::string_view name, f32 fallback) {
    return static_cast<f32>(object.properties.getNumber(name).value_or(static_cast<teserra::f64>(fallback)));
}

// A plant in a wind bends into the room beside it: its quad and UVs widen by kSwayRoom texels either side,
// and its tint's alpha holds its own phase (shaders/sway.frag).
void letSway(scene::SpriteRenderer& sprite, const Art& art, teserra::usize kind, u32 index) {
    const f32 room = kSwayRoom / kTexelsPerUnit;
    const f32 wider = sprite.size.x + (2.0F * room);
    const f32 uvRoom = (sprite.uv.max.x - sprite.uv.min.x) * (room / sprite.size.x);
    sprite.uv.min.x -= uvRoom;
    sprite.uv.max.x += uvRoom;
    sprite.pivot.x = ((sprite.pivot.x * sprite.size.x) + room) / wider;
    sprite.size.x = wider;
    sprite.material = art.sway[kind];
    // The golden ratio spreads the phases; never 0, which would be culled as unseen.
    const f32 phase = static_cast<f32>(index) * 0.6180339F;
    sprite.tint.a = 0.1F + (0.9F * (phase - std::floor(phase)));
}

// Which of the plants that sway a prop is, if one.
std::optional<teserra::usize> plantOf(std::string_view name) {
    for (teserra::usize i = 0; i < kPlants.size(); ++i) {
        if (kPlants[i] == name) {
            return i;
        }
    }
    return std::nullopt;
}

// The clip a moving prop plays; nullptr for a still one.
const Art::Clip* clipOf(const Art& art, std::string_view name) {
    if (name.starts_with("rock") && name.size() == 5 && name[4] >= '1' && name[4] <= '4') {
        return &art.rocks[static_cast<teserra::usize>(name[4] - '1')];
    }
    return nullptr;
}

bool anyTile(scene::TileId tile) {
    return tile != scene::kNoTile;
}

// What stops the bearer's side, which passes the trail wall.
bool notTheWall(scene::TileId tile) {
    return tile != scene::kNoTile && tile != kRaisedTile;
}

// How far below a prop's position it touches the ground: what it sorts by against the characters.
f32 baseOf(std::string_view name) {
    if (name == "castle" || name == "tower" || name == "house" || name == "home" || name == "ruin" ||
        name == "mine") {
        return 0.9F;
    }
    return 0.2F;
}

void placeProps(scene::Scene& level, const Art& art, const assets::TiledMap& map, Island& island) {
    const assets::TiledObjectLayer* props = map.findObjectLayer("props");
    if (props == nullptr) {
        return;
    }
    const renderer::SpriteSheet& sheet = art.world.get();
    u32 index = 0;
    u32 plants = 0;
    for (const assets::TiledObject& object : props->objects) {
        if (object.type != "prop" && object.type != "water") {
            continue;
        }
        const std::optional<teserra::usize> region = sheet.find(std::format("{}_00", object.name));
        if (!region) {
            TESERRA_LOG_WARN(LogCategory::App, "Lantern Rush: the world sheet has no '{}'", object.name);
            continue;
        }
        const teserra::Aabb bounds = scene::tiledObjectBounds(map, object, kTexelsPerUnit);
        const Vec2 at{(bounds.min.x + bounds.max.x) * 0.5F, (bounds.min.y + bounds.max.y) * 0.5F};
        const bool water = object.type == "water";
        const teserra::ecs::Entity prop = level.spawn();
        level.add<scene::Transform>(prop, scene::Transform{.position = {at, 0.0F}});
        scene::SpriteRenderer look{
            .texture = sheet.texture(),
            .uv = sheet.uv(*region),
            .size = sheet.worldSize(*region),
            .pivot = {numberOf(object, "pivot_x", 0.5F), numberOf(object, "pivot_y", 0.5F)},
            .layer = water ? layer::kWater : layer::kActor,
            .sortDepth = water ? 0.0F : -(at.y - baseOf(object.name))};
        if (const std::optional<teserra::usize> plant = plantOf(object.name)) {
            letSway(look, art, *plant, plants++);
        }
        level.add<scene::SpriteRenderer>(prop, look);
        if (object.name == "tree") {
            // Still until something brushes past (rustleTrees).
            level.add<scene::SpriteAnimation>(
                prop, scene::SpriteAnimation{.clip = art.tree, .playing = false, .setSize = false});
            level.add<Tree>(prop, Tree{.trunk = at});
            // Leaves come loose in the canopy, sway and turn on their way down (#467).
            const teserra::ecs::Entity canopy = level.spawn();
            level.add<scene::Transform>(canopy, scene::Transform{.position = {at + Vec2{0.0F, 0.45F}, 0.0F}});
            level.add<scene::ParticleEmitter>(
                canopy, scene::ParticleEmitter{.texture = art.leaf,
                                               .rate = 0.0F,
                                               .maxParticles = 8,
                                               .lifetime = 3.2F,
                                               .lifetimeJitter = 0.8F,
                                               .speed = 0.15F,
                                               .speedJitter = 0.1F,
                                               .spawnArea = {0.6F, 0.5F},
                                               .gravity = {0.0F, -0.55F},
                                               .drag = 0.7F,
                                               .startSize = 0.25F,
                                               .endSize = 0.22F,
                                               .startColor = {.r = 0.62F, .g = 0.68F, .b = 0.07F, .a = 1.0F},
                                               .endColor = {.r = 0.85F, .g = 0.3F, .b = 0.02F, .a = 0.75F},
                                               .blend = scene::SpriteBlend::Alpha,
                                               .layer = layer::kShot,
                                               .startAngleJitter = 3.14F,
                                               .angularVelocityJitter = 1.4F,
                                               .swayAmplitude = 0.28F,
                                               .swayFrequency = 0.55F,
                                               .windInfluence = 1.0F});
            level.add<Leaves>(canopy);
            const IVec2 cell = island.walk.cellAt(at);
            if (island.walk.contains(cell)) {
                island.trees[(static_cast<teserra::usize>(cell.y) * island.walk.width()) +
                             static_cast<teserra::usize>(cell.x)] = prop;
            }
        } else if (const Art::Clip* clip = clipOf(art, object.name)) {
            // Each starts elsewhere in its cycle, so the rocks do not bob in step.
            level.add<scene::SpriteAnimation>(
                prop, scene::SpriteAnimation{
                          .clip = *clip, .setSize = false, .time = static_cast<f32>(index++ % 11U) * 0.13F});
        }
    }
}

// Foam laps every tile of the coast, under the land.
void placeFoam(scene::Scene& level, const Art& art, const scene::TilemapLayer& grass, IVec2 size) {
    for (i32 y = 0; y < size.y; ++y) {
        for (i32 x = 0; x < size.x; ++x) {
            if (grass.tile({x, y}) == scene::kNoTile) {
                continue;
            }
            const bool coast =
                grass.tile({x - 1, y}) == scene::kNoTile || grass.tile({x + 1, y}) == scene::kNoTile ||
                grass.tile({x, y - 1}) == scene::kNoTile || grass.tile({x, y + 1}) == scene::kNoTile;
            if (!coast) {
                continue;
            }
            const teserra::ecs::Entity foam = level.spawn();
            level.add<scene::Transform>(
                foam,
                scene::Transform{.position = {static_cast<f32>(x) + 0.5F, static_cast<f32>(y) + 0.5F, 0.0F}});
            level.add<scene::SpriteRenderer>(foam, scene::SpriteRenderer{.layer = layer::kWater});
            level.add<scene::SpriteAnimation>(foam, scene::SpriteAnimation{.clip = art.foam});
        }
    }
}

} // namespace

bool buildIsland(scene::Scene& level, const Art& art, Island& island) {
    const assets::TiledMap& source = art.map.get();
    teserra::Result<scene::Tilemap> tiles = scene::tilemapFromTiled(source, 0, kTexelsPerUnit);
    if (!tiles) {
        TESERRA_LOG_ERROR(LogCategory::App, "Lantern Rush: {}", tiles.error().message);
        return false;
    }
    const scene::TilemapLayer* collision = tiles->findLayer("collision");
    const scene::TilemapLayer* grass = tiles->findLayer("grass");
    if (collision == nullptr || grass == nullptr) {
        TESERRA_LOG_ERROR(LogCategory::App, "Lantern Rush: the arena needs 'grass' and 'collision' layers");
        return false;
    }
    const IVec2 size{static_cast<i32>(source.size.x), static_cast<i32>(source.size.y)};
    island.size = {static_cast<f32>(size.x), static_cast<f32>(size.y)};
    island.walk = scene::navGridFromTiles(*tiles, *collision, {0, 0}, size);
    island.way = std::make_unique<scene::AsyncFlowField>();
    island.wander = std::make_unique<scene::AsyncFlowField>();
    island.spawn = island.size * 0.5F;
    if (const assets::TiledObjectLayer* objects = source.findObjectLayer("props")) {
        for (const assets::TiledObject& object : objects->objects) {
            if (object.type == "spawn") {
                const teserra::Aabb bounds = scene::tiledObjectBounds(source, object, kTexelsPerUnit);
                island.spawn = {(bounds.min.x + bounds.max.x) * 0.5F, (bounds.min.y + bounds.max.y) * 0.5F};
            }
        }
    }

    placeFoam(level, art, *grass, size);
    island.trees.assign(static_cast<teserra::usize>(island.walk.width()) * island.walk.height(), {});
    placeProps(level, art, source, island);

    // The map stands at the world's origin, so its cells are the world's units.
    island.map = level.spawn();
    level.add<scene::Transform>(island.map);
    level.add<scene::Tilemap>(island.map, std::move(*tiles));
    level.add<scene::TilemapRenderer>(island.map,
                                      scene::TilemapRenderer{.tileset = art.ground, .layer = layer::kGround});
    return true;
}

Vec2 footing(Vec2 position, f32 feet) noexcept {
    return position - Vec2{0.0F, feet - (kFootHeight * 0.5F)};
}

Vec2 walk(const scene::TilemapQuery& query, const scene::TilemapLayer& collision, Vec2 position, Vec2 delta,
          f32 width, f32 feet, bool overWalls) {
    const Vec2 half{width * 0.5F, kFootHeight * 0.5F};
    const auto moveFrom = [&](Vec2 from, Vec2 by) {
        const Vec2 under = footing(from, feet);
        const teserra::Aabb box{{under - half, 0.0F}, {under + half, 0.0F}};
        return scene::moveAgainstTiles(query, collision, overWalls ? notTheWall : anyTile, box, by);
    };
    const scene::MoveResult moved = moveFrom(position, delta);
    Vec2 result = position + moved.moved;
    // Caught by a corner with one side of the box: slide toward the middle of the cell, so nobody walking
    // past a trunk or a cliff's end stays stuck on it.
    const Vec2 under = footing(result, feet);
    if (moved.hitX && std::abs(delta.x) > std::abs(delta.y)) {
        const f32 reach = std::abs(delta.x);
        const f32 nudge = std::clamp(std::floor(under.y) + 0.5F - under.y, -reach, reach);
        result += moveFrom(result, {0.0F, nudge}).moved;
    } else if (moved.hitY && std::abs(delta.y) > std::abs(delta.x)) {
        const f32 reach = std::abs(delta.y);
        const f32 nudge = std::clamp(std::floor(under.x) + 0.5F - under.x, -reach, reach);
        result += moveFrom(result, {nudge, 0.0F}).moved;
    }
    return result;
}

Vec2 pushedOut(const scene::TilemapQuery& query, const scene::TilemapLayer& collision, Vec2 position,
               f32 width, f32 feet) {
    const Vec2 half{width * 0.5F, kFootHeight * 0.5F};
    const Vec2 under = footing(position, feet);
    const teserra::Aabb box{{under - half, 0.0F}, {under + half, 0.0F}};
    const std::optional<Vec2> way = scene::pushOutOfTiles(query, collision, anyTile, box, 4.0F);
    return way ? position + *way : position;
}

bool canStand(const Island& island, Vec2 position, f32 width, f32 feet, f32 slack, bool overWalls) noexcept {
    // The box is narrower than a cell, so its corners cover it.
    const Vec2 under = footing(position, feet);
    const f32 x = (width * 0.5F) + slack;
    const f32 y = (kFootHeight * 0.5F) + slack;
    for (const Vec2 corner : {Vec2{-x, -y}, Vec2{x, -y}, Vec2{-x, y}, Vec2{x, y}}) {
        const teserra::IVec2 cell = island.walk.cellAt(under + corner);
        if (island.walk.blocked(cell) && !(overWalls && island.isRaised(cell))) {
            return false;
        }
    }
    return true;
}

} // namespace lantern
