// The trail wall (#496, #497): hold the middle button and draw, or hold Q (the gamepad's right bumper) and
// walk; on release the line becomes a wall of the cells under it. Its pieces rise one after another, block
// the goblins (their way and their feet; the bearer, the clones, the sheep and the arrows pass), and crumble
// again. Goblins where a piece rises are pushed out by chase() and chiefs(). The rules are in wall.hpp.

#include "combat.hpp"
#include "wall.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace lantern {

/// One cell of the wall that stands.
struct WallPiece {
    teserra::IVec2 cell{};
    teserra::ecs::Entity stone{};
    bool rose = false;
    bool fell = false;
};

/// The line being drawn and the wall that stands (a world resource).
struct Walls {
    std::vector<teserra::Vec2> line;
    bool drawing = false;
    bool byMouse = false;
    std::vector<WallPiece> pieces;
    /// Seconds since the wall was made.
    teserra::f32 age = 0.0F;
    /// The dots showing the line while it is drawn.
    std::array<teserra::ecs::Entity, 48> dots{};
};

} // namespace lantern

TESERRA_COMPONENT(lantern::Walls, "LanternWalls");

namespace lantern {

namespace ecs = teserra::ecs;
namespace scene = teserra::scene;
namespace platform = teserra::platform;
using teserra::Color;
using teserra::f32;
using teserra::IVec2;
using teserra::u32;
using teserra::usize;
using teserra::Vec2;
using teserra::Vec3;
using teserra::math::length;

namespace {

/// The stone's art stands this tall on its cell, a little over it so that it looks raised.
constexpr Vec2 kStoneSize{1.04F, 1.35F};
/// The line takes a new point this far from the last one.
constexpr f32 kPointApart = 0.2F;
constexpr usize kMostPoints = 400;
/// The seconds between the demo's walls (the first: GameState) and how far toward a goblin it draws one.
constexpr f32 kDemoEvery = 30.0F;
constexpr f32 kDemoReach = 3.0F;

void showLine(ecs::SystemContext& ctx, const Walls& walls) {
    usize shown = 0;
    // A dot every few points, spread over the line.
    const usize every = std::max<usize>(2, (walls.line.size() / walls.dots.size()) + 1);
    for (usize i = 0; i < walls.dots.size(); ++i) {
        const usize at = i * every;
        const bool used = walls.drawing && at < walls.line.size();
        if (scene::Transform* transform = ctx.tryGet<scene::Transform>(walls.dots[i]); transform && used) {
            transform->setPosition2D(walls.line[at]);
        }
        if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(walls.dots[i])) {
            sprite->visible = used;
        }
        shown += used ? 1 : 0;
    }
}

// Raises the wall along the line, on the cells that are open ground; false if too few are.
bool build(ecs::SystemContext& ctx, GameState& state, Walls& walls, const Island& island) {
    walls.pieces.clear();
    for (const IVec2 cell : wallCells(walls.line, balance::kWallCells)) {
        if (!island.walk.blocked(cell)) {
            walls.pieces.push_back({.cell = cell});
        }
    }
    if (walls.pieces.size() < balance::kWallLeast) {
        walls.pieces.clear();
        return false;
    }
    walls.age = 0.0F;
    state.wallWait = balance::kWallCooldown;
    playSound(ctx, state, ctx.resource<const Art>().latch);
    state.shakeRequest += 0.25F;
    return true;
}

// A stone the bearer stands on or behind turns half clear, so that nobody loses sight of them.
void seeThrough(ecs::SystemContext& ctx, const Walls& walls, Vec2 feet) {
    for (const WallPiece& piece : walls.pieces) {
        if (scene::SpriteRenderer* sprite = ctx.tryGet<scene::SpriteRenderer>(piece.stone)) {
            const f32 across = std::abs(feet.x - (static_cast<f32>(piece.cell.x) + 0.5F));
            const f32 up = feet.y - static_cast<f32>(piece.cell.y);
            sprite->tint.a = across < 0.9F && up > -0.1F && up < 1.6F ? 0.4F : 1.0F;
        }
    }
}

// The next piece to rise or fall, if its time has come.
void tend(ecs::SystemContext& ctx, GameState& state, Walls& walls, Island& island,
          scene::TilemapLayer& collision) {
    const Art& art = ctx.resource<const Art>();
    ecs::Commands& commands = ctx.commands();
    bool standing = false;
    for (usize i = 0; i < walls.pieces.size(); ++i) {
        WallPiece& piece = walls.pieces[i];
        const f32 rises = static_cast<f32>(i) * balance::kWallStagger;
        const f32 falls = balance::kWallSeconds + rises;
        const Vec2 base{static_cast<f32>(piece.cell.x) + 0.5F, static_cast<f32>(piece.cell.y)};
        const Vec2 middle = base + Vec2{0.0F, 0.5F};
        if (!piece.rose && walls.age >= rises) {
            piece.rose = true;
            collision.setTile(piece.cell, kRaisedTile);
            island.walk.setBlocked(piece.cell, true);
            island.raised.push_back(piece.cell);
            // Out of the ground: from flat to full height, with a little spring.
            piece.stone = commands.create();
            commands.add<scene::Transform>(
                piece.stone, scene::Transform{.position = {base, 0.0F}, .scale = {1.0F, 0.05F, 1.0F}});
            commands.add<scene::SpriteRenderer>(piece.stone,
                                                scene::SpriteRenderer{.texture = art.wall,
                                                                      .size = kStoneSize,
                                                                      .pivot = {0.5F, 1.0F},
                                                                      .layer = layer::kActor,
                                                                      .sortDepth = -(base.y + 0.2F)});
            scene::Tween rise;
            static_cast<void>(rise.add(scene::TweenTrack::scale({1.0F, 0.05F, 1.0F}, Vec3{1.0F},
                                                                balance::kWallRise, teserra::Ease::BackOut)));
            commands.add<scene::Tween>(piece.stone, rise);
            puffAt(state, middle);
        }
        if (piece.rose && !piece.fell && walls.age >= falls) {
            piece.fell = true;
            collision.setTile(piece.cell, scene::kNoTile);
            island.walk.setBlocked(piece.cell, false);
            std::erase(island.raised, piece.cell);
            if (scene::Tween* tween = ctx.tryGet<scene::Tween>(piece.stone)) {
                scene::Tween sink;
                static_cast<void>(sink.add(scene::TweenTrack::scale(
                    Vec3{1.0F}, {1.1F, 0.0F, 1.0F}, balance::kWallRise, teserra::Ease::QuadIn)));
                *tween = sink;
            }
            puffAt(state, middle);
            if (i == 0) {
                playSound(ctx, state, art.chestOpen);
            }
        }
        if (piece.fell && walls.age >= falls + balance::kWallRise && !piece.stone.isNull()) {
            commands.destroy(piece.stone);
            piece.stone = {};
        }
        standing = standing || !piece.fell || !piece.stone.isNull();
    }
    if (!standing) {
        walls.pieces.clear();
    }
}

// The demo draws a wall across the nearest goblin now and then, so the push out of it shows too.
void demoDraw(ecs::SystemContext& ctx, GameState& state, Walls& walls, const Island& island, Vec2 bearer) {
    std::optional<Vec2> nearest;
    for (auto [entity, transform, enemy] : ctx.view<const scene::Transform, const Enemy>()) {
        const Vec2 at = transform.position2D();
        const f32 distance = length(at - bearer);
        if (distance > 1.5F && distance < 10.0F && (!nearest || distance < length(*nearest - bearer))) {
            nearest = at;
        }
    }
    if (!nearest) {
        state.wallDemoNext = state.seconds + 1.0F;
        return;
    }
    const Vec2 toward = (*nearest - bearer) / length(*nearest - bearer);
    const Vec2 middle = footing(bearer + (toward * std::min(length(*nearest - bearer), kDemoReach)), kFeet);
    const Vec2 across{-toward.y, toward.x};
    walls.line = {middle - (across * 4.0F), middle + (across * 4.0F)};
    state.wallWait = 0.0F; // the demo does not wait the two minutes out
    if (build(ctx, state, walls, island)) {
        state.wallDemoNext = state.seconds + kDemoEvery;
        TESERRA_LOG_INFO(teserra::LogCategory::App,
                         "Lantern Rush: the demo draws a wall of {} pieces at {:.0f} s", walls.pieces.size(),
                         state.seconds);
    } else {
        state.wallDemoNext = state.seconds + 1.0F;
    }
}

void raiseWalls(ecs::SystemContext& ctx) {
    GameState& state = ctx.resource<GameState>();
    Walls& walls = ctx.resource<Walls>();
    if (state.phase != RoundPhase::Playing || state.stressEnemies > 0) {
        // Whatever was being drawn is dropped; a standing wall waits with the round.
        if (walls.drawing) {
            walls.drawing = false;
            showLine(ctx, walls);
        }
        return;
    }
    const f32 dt = ctx.resource<const scene::Time>().deltaSeconds();
    state.wallWait = std::max(0.0F, state.wallWait - dt);
    Island& island = ctx.resource<Island>();
    scene::Tilemap* map = ctx.tryGet<scene::Tilemap>(island.map);
    scene::TilemapLayer* collision = map != nullptr ? map->findLayer("collision") : nullptr;
    const scene::Transform* player = ctx.tryGet<const scene::Transform>(state.player);
    if (collision == nullptr || player == nullptr) {
        return;
    }
    const Vec2 bearer = player->position2D();
    if (!walls.pieces.empty()) {
        walls.age += dt;
        tend(ctx, state, walls, island, *collision);
        seeThrough(ctx, walls, footing(bearer, kFeet));
        return;
    }
    const auto& input = ctx.resource<const platform::Input>();
    const std::optional<u32> pad = input.firstGamepad();
    const bool keyHeld =
        input.isDown(platform::Key::Q) || (pad && input.isDown(*pad, platform::GamepadButton::RightBumper));
    const bool keyPressed = input.wasPressed(platform::Key::Q) ||
                            (pad && input.wasPressed(*pad, platform::GamepadButton::RightBumper));
    if (!walls.drawing) {
        if (state.autoplay) {
            if (state.seconds >= state.wallDemoNext) {
                demoDraw(ctx, state, walls, island, bearer);
            }
            return;
        }
        if (state.wallWait > 0.0F) {
            return;
        }
        const bool mouse =
            input.wasPressed(platform::MouseButton::Middle) && !ctx.resource<const scene::UiPointer>().overUi;
        if (!mouse && !keyPressed) {
            return;
        }
        walls.drawing = true;
        walls.byMouse = mouse;
        walls.line.clear();
    }
    const std::optional<Vec2> point =
        walls.byMouse ? cursorOnGround(ctx, state) : std::optional<Vec2>{footing(bearer, kFeet)};
    // A full wall takes no more of the line, which shows that it is full.
    if (point && walls.line.size() < kMostPoints &&
        (walls.line.empty() || length(*point - walls.line.back()) >= kPointApart) &&
        wallCells(walls.line, balance::kWallCells + 1).size() <= balance::kWallCells) {
        walls.line.push_back(*point);
    }
    const bool held = walls.byMouse ? input.isDown(platform::MouseButton::Middle) : keyHeld;
    if (!held) {
        walls.drawing = false;
        build(ctx, state, walls, island);
    }
    showLine(ctx, walls);
}

} // namespace

void addWalls(scene::Scene& level, const Art& art) {
    Walls walls;
    for (ecs::Entity& dot : walls.dots) {
        dot = level.spawn();
        level.add<scene::Transform>(dot);
        level.add<scene::SpriteRenderer>(
            dot, scene::SpriteRenderer{.texture = art.glow,
                                       .size = Vec2{0.55F},
                                       .tint = {.r = 0.75F, .g = 0.85F, .b = 1.0F, .a = 0.9F},
                                       .emissive = true,
                                       .layer = layer::kRing,
                                       .visible = false});
    }
    level.world().insertResource<Walls>(walls);
    level.systems()
        .add(ecs::Phase::Update, "lantern_walls", raiseWalls)
        .writesResource<GameState>()
        .writesResource<Walls>()
        .writesResource<Island>()
        .readsResource<Art>()
        .readsResource<scene::Time>()
        .readsResource<scene::UiScreen>()
        .readsResource<scene::UiPointer>()
        .readsResource<scene::UiSettings>()
        .readsResource<platform::Input>()
        .readsResource<teserra::audio::Audio>()
        .reads<Enemy>()
        .writes<scene::Tilemap>()
        .writes<scene::Transform>()
        .writes<scene::SpriteRenderer>()
        .writes<scene::Tween>()
        .after("lantern_move_player")
        .before("lantern_chase");
}

void clearWalls(ecs::World& world) {
    Walls& walls = world.resource<Walls>();
    Island& island = world.resource<Island>();
    scene::Tilemap* map = world.tryGet<scene::Tilemap>(island.map);
    scene::TilemapLayer* collision = map != nullptr ? map->findLayer("collision") : nullptr;
    // The map is as it was before the wall.
    for (const IVec2 cell : island.raised) {
        if (collision != nullptr) {
            collision->setTile(cell, scene::kNoTile);
        }
        island.walk.setBlocked(cell, false);
    }
    island.raised.clear();
    for (const WallPiece& piece : walls.pieces) {
        if (!piece.stone.isNull()) {
            world.destroy(piece.stone);
        }
    }
    walls.pieces.clear();
    walls.drawing = false;
    for (const ecs::Entity dot : walls.dots) {
        if (scene::SpriteRenderer* sprite = world.tryGet<scene::SpriteRenderer>(dot)) {
            sprite->visible = false;
        }
    }
}

} // namespace lantern
