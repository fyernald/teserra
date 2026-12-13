// Platformer: a side-scrolling level with a parallax background (#618). A round hero runs and jumps over
// hills, pits and floating planks, collects coins, and a camera rides a shot that follows it: with a dead
// zone, a look-ahead, limits at the ends of the level and a zoom that moves in whole pixel steps. Four layers
// of background (a sky that stays on the screen, mountains, hills and pines) scroll by a fraction of the
// camera and repeat for ever. Touching the flag, or F, blends the camera to a close-up shot of the flag and
// back.
//
//   A / D, arrows    run
//   Space, W, Up     jump (hold for a higher one)
//   Z / X            zoom the camera in and out, in whole pixel steps
//   F                blend to the flag's shot and back
//   R                back to the start
//   Esc              quit
//
//   teserra_platformer                                  until Escape or close
//   teserra_platformer --frames 120 --hidden-window     smoke run
//   teserra_platformer --autoplay                       the hero runs and jumps by itself
//
// What it shows: the tilemap and moveInTilemap() for the ground, CameraFollow, CameraLimits, CameraZoom with
// wholePixels, CameraBlend between two shots (the output is the only entity with a Camera; the shots are
// plain entities), ParallaxLayer with repeat and a factor of 0 for the sky, and the world drawn at 320x180
// and scaled by whole factors. Its art is drawn in code, like the demo game's.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;

// Components: plain data.
struct Hero {
    Vec2 velocity{0.0F};
    bool grounded = false;
    f32 coyote = 0.0F;     // seconds left to jump after leaving the ground
    f32 jumpBuffer = 0.0F; // seconds a jump pressed too early waits for the ground
};
struct Coin {};

TESERRA_COMPONENT(Hero, "Hero");
TESERRA_COMPONENT(Coin, "Coin");

namespace {

// The world: 16 art texels per world unit, drawn at 320x180, so the camera shows 20 x 11.25 units at zoom 1.
constexpr f32 kPixelsPerUnit = 16.0F;
constexpr UVec2 kResolution{320U, 180U};
constexpr f32 kViewHeight = 180.0F / kPixelsPerUnit;

// The level, in tiles: a ground that rises in steps, pits, and floating planks.
constexpr i32 kLevelWidth = 150;
constexpr f32 kLevelHeight = 14.0F;
constexpr i32 kFlagColumn = kLevelWidth - 7;

// The hero.
constexpr f32 kRunSpeed = 7.0F;
constexpr f32 kGroundAcceleration = 70.0F;
constexpr f32 kAirAcceleration = 35.0F;
constexpr f32 kGravity = 45.0F;
constexpr f32 kJumpSpeed = 15.0F; // about 2.5 units high
constexpr f32 kMaxFallSpeed = 25.0F;
constexpr f32 kCoyoteTime = 0.1F;
constexpr f32 kJumpBufferTime = 0.12F;
constexpr f32 kFallLimit = -4.0F; // below this the hero is back at the start

// The art: cells of 16x16 texels in one texture, left to right.
constexpr u32 kCellSize = 16;
enum Cell : u8 {
    Grass,
    Dirt,
    Plank,
    HeroCell,
    CoinCell,
    FlagCell,
    CellCount
};
constexpr u32 kAtlasWidth = kCellSize * static_cast<u32>(CellCount);

// Parallax strips: seamless, so a whole number of waves fits their width.
constexpr u32 kStripWidth = 512;
constexpr f32 kStripUnits = static_cast<f32>(kStripWidth) / kPixelsPerUnit; // 32 world units per repeat

// Sprite layers, back to front.
constexpr i16 kSkyLayer = -100;
constexpr i16 kMountainLayer = -90;
constexpr i16 kHillLayer = -80;
constexpr i16 kPineLayer = -70;
constexpr i16 kCoinLayer = 5;
constexpr i16 kHeroLayer = 10;

// What the systems and the frame loop share.
struct Game {
    ecs::Entity map{};
    ecs::Entity hero{};
    ecs::Entity flag{};
    ecs::Entity camera{};
    ecs::Entity heroShot{};
    ecs::Entity flagShot{};
    Vec2 spawn{0.0F};
    u32 coins = 0;
    u32 totalCoins = 0;
    bool onFlagShot = false;
    bool autoplay = false;
    f32 seconds = 0.0F;
};

using Texel = std::array<u8, 4>;

// The pixels of a texture of `size`, from `texel(x, y)` with y counting from the top.
template <typename F>
std::vector<std::byte> paint(UVec2 size, F&& texel) {
    std::vector<std::byte> bytes(usize{size.x} * size.y * 4);
    for (u32 y = 0; y < size.y; ++y) {
        for (u32 x = 0; x < size.x; ++x) {
            const Texel color = texel(x, y);
            const usize at = ((usize{y} * size.x) + x) * 4;
            for (usize channel = 0; channel < 4; ++channel) {
                bytes[at + channel] = std::byte{color[channel]};
            }
        }
    }
    return bytes;
}

constexpr Texel kClear{0, 0, 0, 0};

u8 channel(f32 value) {
    return static_cast<u8>(std::clamp(value, 0.0F, 255.0F));
}

Texel mix(const Texel& a, const Texel& b, f32 t) {
    Texel out{};
    for (usize i = 0; i < 4; ++i) {
        out[i] = channel((static_cast<f32>(a[i]) * (1.0F - t)) + (static_cast<f32>(b[i]) * t));
    }
    return out;
}

f32 distance(f32 x, f32 y, f32 centerX, f32 centerY) {
    return std::sqrt(((x - centerX) * (x - centerX)) + ((y - centerY) * (y - centerY)));
}

// The cells of the atlas. (x, y) is inside the cell, y from the top.
Texel cellTexel(u32 cell, u32 x, u32 y) {
    const f32 fx = static_cast<f32>(x);
    const f32 fy = static_cast<f32>(y);
    const bool speck = ((x * 7) + (y * 13)) % 11 == 0;
    switch (cell) {
        case Grass:
            if (y < 4) {
                return y == 0 ? Texel{128, 214, 92, 255} : Texel{86, 176, 72, 255};
            }
            return speck ? Texel{150, 106, 68, 255} : Texel{122, 84, 52, 255};
        case Dirt:
            return speck ? Texel{150, 106, 68, 255} : Texel{122, 84, 52, 255};
        case Plank: {
            const bool edge = y == 0 || y == 15 || x == 0 || x == 15;
            const bool grain = (x + (y / 4)) % 5 == 0;
            return edge    ? Texel{96, 62, 34, 255}
                   : grain ? Texel{190, 138, 80, 255}
                           : Texel{208, 158, 94, 255};
        }
        case HeroCell: {
            if ((y == 6 || y == 7) && (x == 5 || x == 10)) {
                return Texel{28, 22, 40, 255}; // eyes
            }
            const f32 d = distance(fx, fy, 7.5F, 7.5F);
            if (d < 6.0F) {
                return y < 5 ? Texel{255, 190, 110, 255} : Texel{238, 140, 60, 255};
            }
            return d < 7.2F ? Texel{28, 22, 40, 255} : kClear;
        }
        case CoinCell: {
            const f32 d = distance(fx, fy, 7.5F, 7.5F);
            if (d < 2.0F) {
                return Texel{255, 248, 190, 255};
            }
            if (d < 4.5F) {
                return Texel{248, 196, 48, 255};
            }
            return d < 5.5F ? Texel{170, 110, 20, 255} : kClear;
        }
        case FlagCell: {
            if (x == 2 && y >= 1) {
                return Texel{220, 220, 230, 255}; // the pole
            }
            const bool cloth = x >= 3 && x <= 12 && y >= 1 && y <= 7 && x <= 12 - (y / 2);
            return cloth ? Texel{222, 64, 70, 255} : kClear;
        }
        default:
            return kClear;
    }
}

// A seamless ridge: the height in texels at column `x` of a strip, a few waves that each fit the width.
f32 ridge(u32 x, f32 base, f32 amplitude, f32 phase) {
    const f32 t = 6.2831853F * static_cast<f32>(x) / static_cast<f32>(kStripWidth);
    return base + (amplitude * std::sin((2.0F * t) + phase)) +
           (amplitude * 0.5F * std::sin((5.0F * t) + (2.0F * phase))) +
           (amplitude * 0.25F * std::sin((11.0F * t) + (3.0F * phase)));
}

Texel mountainTexel(u32 x, u32 y, u32 height) {
    const f32 above = static_cast<f32>(height - 1 - y); // texels above the strip's bottom
    const f32 top = ridge(x, 70.0F, 22.0F, 0.6F);
    if (above > top) {
        return kClear;
    }
    if (above > 88.0F) {
        return Texel{236, 240, 250, 255}; // a snow cap on the high peaks
    }
    return above > top - 2.0F ? Texel{128, 148, 190, 255} : Texel{96, 112, 160, 255};
}

Texel hillTexel(u32 x, u32 y, u32 height) {
    const f32 above = static_cast<f32>(height - 1 - y);
    const f32 top = ridge(x, 54.0F, 14.0F, 2.1F);
    if (above > top) {
        return kClear;
    }
    return above > top - 2.0F ? Texel{110, 176, 122, 255} : Texel{64, 132, 110, 255};
}

Texel pineTexel(u32 x, u32 y, u32 height) {
    const f32 above = static_cast<f32>(height - 1 - y);
    const u32 tree = x / 64;
    const f32 dx = std::abs(static_cast<f32>(x % 64) - 31.5F);
    const f32 treeHeight = 70.0F + (static_cast<f32>((tree * 5) % 4) * 8.0F);
    if (dx <= 2.0F && above < 16.0F) {
        return Texel{70, 48, 38, 255}; // the trunk
    }
    if (above >= 12.0F && above < treeHeight && dx <= ((treeHeight - above) * 0.45F) + 1.0F) {
        // Branches: the width steps in and out every few texels.
        const bool stepped = static_cast<u32>(above) % 14 < 4;
        const bool lit = static_cast<f32>(x % 64) < 31.5F;
        if (stepped) {
            return Texel{36, 84, 64, 255};
        }
        return lit ? Texel{58, 122, 84, 255} : Texel{44, 100, 70, 255};
    }
    return kClear;
}

Texel skyTexel(u32 y, u32 height) {
    // Bands from deep blue at the top to a pale horizon, five texels each.
    const f32 t = std::floor(static_cast<f32>(y) / 5.0F) * 5.0F / static_cast<f32>(height - 1);
    return mix(Texel{54, 84, 150, 255}, Texel{176, 212, 236, 255}, t);
}

// The tiles: tile id n shows cell n - 1.
constexpr scene::TileId kGrassTile = Grass + 1;
constexpr scene::TileId kDirtTile = Dirt + 1;
constexpr scene::TileId kPlankTile = Plank + 1;

// The height of the ground at column `x`, in tiles: it rises in steps of one or two.
i32 groundTop(i32 x) {
    return 3 + (((x / 14) % 4) == 3 ? 1 : 0) + ((x / 37) % 2);
}

// A gap in the ground, three tiles wide.
bool isPit(i32 x) {
    return x > 18 && x < kLevelWidth - 14 && (x % 29) >= 25 && (x % 29) <= 27;
}

assets::Asset<renderer::Texture> makeTexture(engine::App& app, std::string_view path, UVec2 size,
                                             const std::vector<std::byte>& texels, std::string_view name) {
    rhi::Device& device = app.device();
    return app.assets().load<renderer::Texture>(
        path, [&] { return renderer::Texture::create(device, size, texels, rhi::Format::Rgba8Srgb, name); });
}

// A sprite of the whole of `texture`, `size` world units big, its bottom center at the entity.
scene::SpriteRenderer strip(const assets::Asset<renderer::Texture>& texture, Vec2 size, i16 layer) {
    scene::SpriteRenderer sprite;
    sprite.texture = texture;
    sprite.size = size;
    sprite.pivot = {0.5F, 1.0F};
    sprite.layer = layer;
    return sprite;
}

// A background layer: a root entity with a ParallaxLayer and three copies of the strip side by side, so that
// the picture covers the view plus half a repeat to each side wherever the layer is.
void addStripLayer(scene::Scene& level, const assets::Asset<renderer::Texture>& texture, f32 height,
                   f32 factorX, f32 originY, i16 layer) {
    const ecs::Entity root = level.spawn();
    level.add<scene::Transform>(root);
    level.add<scene::ParallaxLayer>(root, scene::ParallaxLayer{.factor = {factorX, 1.0F},
                                                               .origin = {0.0F, originY},
                                                               .repeat = {kStripUnits, 0.0F}});
    for (const f32 offset : {-kStripUnits, 0.0F, kStripUnits}) {
        const ecs::Entity copy = level.spawn();
        level.add<scene::Transform>(copy, scene::Transform{.position = {offset, 0.0F, 0.0F}});
        level.add<scene::SpriteRenderer>(copy, strip(texture, {kStripUnits, height}, layer));
        scene::setParent(level.world(), copy, root);
    }
}

ecs::Entity addSprite(scene::Scene& level, const scene::Tileset& tileset, Cell cell, Vec2 position, Vec2 size,
                      i16 layer) {
    const ecs::Entity entity = level.spawn();
    level.add<scene::Transform>(entity, scene::Transform{.position = {position, 0.0F}});
    scene::SpriteRenderer sprite = scene::spriteFromSheet(tileset.sheet(), cell);
    sprite.size = size;
    sprite.layer = layer;
    level.add<scene::SpriteRenderer>(entity, sprite);
    return entity;
}

void addCoin(scene::Scene& level, const scene::Tileset& tileset, Game& game, Vec2 position) {
    const ecs::Entity coin = addSprite(level, tileset, CoinCell, position, Vec2{0.8F}, kCoinLayer);
    level.add<Coin>(coin);
    ++game.totalCoins;
}

// The ground and the planks go into one tilemap layer, which is also what the hero collides with.
void buildTiles(scene::Scene& level, const assets::Asset<scene::Tileset>& tileset, Game& game) {
    scene::Tilemap map;
    scene::TilemapLayer& ground = map.addLayer("ground");
    for (i32 x = 0; x < kLevelWidth; ++x) {
        if (isPit(x)) {
            continue;
        }
        const i32 top = groundTop(x);
        for (i32 y = 0; y < top; ++y) {
            ground.setTile({x, y}, y == top - 1 ? kGrassTile : kDirtTile);
        }
    }
    // Walls at both ends keep the hero in the level.
    for (i32 y = 0; y < static_cast<i32>(kLevelHeight); ++y) {
        ground.setTile({-1, y}, kDirtTile);
        ground.setTile({kLevelWidth, y}, kDirtTile);
    }
    // Planks: a low one the hero jumps up to, a higher one above it, a few tiles after each other.
    for (i32 start = 14; start < kLevelWidth - 20; start += 18) {
        i32 base = 0;
        for (i32 x = start; x < start + 9; ++x) {
            base = std::max(base, groundTop(x));
        }
        for (i32 x = start; x < start + 4; ++x) {
            ground.setTile({x, base + 1}, kPlankTile);
        }
        for (i32 x = start + 5; x < start + 9; ++x) {
            ground.setTile({x, base + 3}, kPlankTile);
        }
    }
    game.map = level.spawn();
    level.add<scene::Transform>(game.map);
    level.add<scene::Tilemap>(game.map, std::move(map));
    level.add<scene::TilemapRenderer>(game.map, scene::TilemapRenderer{.tileset = tileset});
}

void buildCoins(scene::Scene& level, const scene::Tileset& tileset, Game& game) {
    for (i32 start = 14; start < kLevelWidth - 20; start += 18) {
        i32 base = 0;
        for (i32 x = start; x < start + 9; ++x) {
            base = std::max(base, groundTop(x));
        }
        for (i32 i = 0; i < 3; ++i) {
            addCoin(level, tileset, game,
                    {static_cast<f32>(start + 1 + i) + 0.5F, static_cast<f32>(base + 2) + 0.7F});
            addCoin(level, tileset, game,
                    {static_cast<f32>(start + 6 + i) + 0.5F, static_cast<f32>(base + 4) + 0.7F});
        }
    }
    for (i32 x = 6; x < kLevelWidth - 10; x += 9) {
        if (!isPit(x)) {
            addCoin(level, tileset, game,
                    {static_cast<f32>(x) + 0.5F, static_cast<f32>(groundTop(x)) + 0.7F});
        }
    }
}

// Systems: free functions that see the world through their SystemContext.

void moveHero(ecs::SystemContext& ctx) {
    Game& game = ctx.resource<Game>();
    const auto& input = ctx.resource<const platform::Input>();
    const f32 dt = std::min(ctx.resource<const scene::Time>().deltaSeconds(), 1.0F / 30.0F);
    game.seconds += dt;

    // The wish of the player, or of the autoplay: the keys, or a hero that runs on and jumps every so often.
    f32 direction =
        input.axis2D(platform::Key::A, platform::Key::D, platform::Key::S, platform::Key::W).x +
        input.axis2D(platform::Key::Left, platform::Key::Right, platform::Key::Down, platform::Key::Up).x;
    bool jumpPressed = input.wasPressed(platform::Key::Space) || input.wasPressed(platform::Key::W) ||
                       input.wasPressed(platform::Key::Up);
    bool jumpHeld = input.isDown(platform::Key::Space) || input.isDown(platform::Key::W) ||
                    input.isDown(platform::Key::Up);
    if (game.autoplay) {
        constexpr f32 kPeriod = 0.9F;
        const f32 phase = std::fmod(game.seconds, kPeriod);
        direction = 1.0F;
        jumpPressed = phase < dt;
        jumpHeld = phase < 0.35F;
    }
    direction = std::clamp(direction, -1.0F, 1.0F);

    for (auto [entity, transform, hero, collider] :
         ctx.view<scene::Transform, Hero, const scene::Collider>()) {
        const f32 acceleration = (hero.grounded ? kGroundAcceleration : kAirAcceleration) * dt;
        const f32 wanted = direction * kRunSpeed;
        hero.velocity.x += std::clamp(wanted - hero.velocity.x, -acceleration, acceleration);

        hero.coyote = hero.grounded ? kCoyoteTime : hero.coyote - dt;
        hero.jumpBuffer = jumpPressed ? kJumpBufferTime : hero.jumpBuffer - dt;
        if (hero.jumpBuffer > 0.0F && hero.coyote > 0.0F) {
            hero.velocity.y = kJumpSpeed;
            hero.jumpBuffer = 0.0F;
            hero.coyote = 0.0F;
        }
        // Letting go of the jump while rising makes it lower: the fall pulls twice as hard.
        const f32 pull = hero.velocity.y > 0.0F && !jumpHeld ? 2.0F * kGravity : kGravity;
        hero.velocity.y = std::max(hero.velocity.y - (pull * dt), -kMaxFallSpeed);

        const Aabb box = scene::colliderBounds(collider, transform.position);
        const scene::MoveResult moved =
            scene::moveInTilemap(ctx, game.map, "ground", box, hero.velocity * dt);
        transform.setPosition2D(transform.position2D() + moved.moved);
        if (moved.hitX) {
            hero.velocity.x = 0.0F;
        }
        hero.grounded = moved.hitY && hero.velocity.y <= 0.0F;
        if (moved.hitY) {
            hero.velocity.y = 0.0F;
        }
        if (direction != 0.0F) {
            transform.scale.x = direction > 0.0F ? 1.0F : -1.0F; // faces where it runs
        }
        if (transform.position.y < kFallLimit) {
            transform.setPosition2D(game.spawn);
            hero = Hero{};
        }
    }
}

// Coins the hero touches are collected; the flag takes the camera to its own shot.
void collect(ecs::SystemContext& ctx) {
    Game& game = ctx.resource<Game>();
    Vec2 heroAt{0.0F};
    for (const auto& [entity, transform, hero] : ctx.view<const scene::Transform, const Hero>()) {
        heroAt = transform.position2D();
    }
    for (const auto& [entity, transform, coin] : ctx.view<const scene::Transform, const Coin>()) {
        const Vec2 away = transform.position2D() - heroAt;
        if (std::abs(away.x) < 0.7F && std::abs(away.y) < 0.8F) {
            ctx.commands().destroy(entity);
            ++game.coins;
        }
    }
    if (const auto* flag = ctx.tryGet<const scene::Transform>(game.flag);
        flag != nullptr && !game.onFlagShot && std::abs(flag->position.x - heroAt.x) < 1.0F) {
        game.onFlagShot = true; // the frame loop starts the blend when it sees this change
    }
}

// Blends the camera to `shot`: from where it is now, so a blend that is on its way does not jump.
void blendTo(scene::Scene& level, const Game& game, ecs::Entity shot, f32 duration) {
    level.world().get<scene::CameraBlend>(game.camera) = scene::CameraBlend{.to = shot, .duration = duration};
}

void respawn(scene::Scene& level, Game& game) {
    auto& hero = level.world().get<scene::Transform>(game.hero);
    hero.setPosition2D(game.spawn);
    level.world().get<Hero>(game.hero) = Hero{};
    game.onFlagShot = false;
    blendTo(level, game, game.heroShot, 0.8F);
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    engine::App app{{
        .title = "Teserra platformer",
        .windowSize = {1280, 720},
        .sceneTarget = {.resolution = kResolution,
                        .letterboxColor = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
        .spritePass = {.filter = rhi::Filter::Nearest},
        .args = {argc, argv},
    }};
    if (!app.isInitialized()) {
        return 1;
    }

    // The art: the atlas of tiles and sprites, and one texture per background layer.
    const assets::Asset<renderer::Texture> atlas =
        makeTexture(app, "game://atlas", {kAtlasWidth, kCellSize},
                    paint({kAtlasWidth, kCellSize},
                          [](u32 x, u32 y) { return cellTexel(x / kCellSize, x % kCellSize, y); }),
                    "Atlas");
    constexpr u32 kMountainHeight = 128;
    constexpr u32 kHillHeight = 96;
    constexpr u32 kPineHeight = 112;
    constexpr u32 kSkyHeight = 45;
    const assets::Asset<renderer::Texture> mountains =
        makeTexture(app, "game://mountains", {kStripWidth, kMountainHeight},
                    paint({kStripWidth, kMountainHeight},
                          [](u32 x, u32 y) { return mountainTexel(x, y, kMountainHeight); }),
                    "Mountains");
    const assets::Asset<renderer::Texture> hills = makeTexture(
        app, "game://hills", {kStripWidth, kHillHeight},
        paint({kStripWidth, kHillHeight}, [](u32 x, u32 y) { return hillTexel(x, y, kHillHeight); }),
        "Hills");
    const assets::Asset<renderer::Texture> pines = makeTexture(
        app, "game://pines", {kStripWidth, kPineHeight},
        paint({kStripWidth, kPineHeight}, [](u32 x, u32 y) { return pineTexel(x, y, kPineHeight); }),
        "Pines");
    const assets::Asset<renderer::Texture> sky =
        makeTexture(app, "game://sky", {1, kSkyHeight},
                    paint({1, kSkyHeight}, [](u32, u32 y) { return skyTexel(y, kSkyHeight); }), "Sky");

    // Tiles 1 to 3 (grass, dirt, plank) are solid.
    std::vector<scene::TileProperties> properties(CellCount);
    for (const Cell solid : {Grass, Dirt, Plank}) {
        properties[solid].solid = true;
    }
    const assets::Asset<scene::Tileset> tileset = app.assets().load<scene::Tileset>("game://tileset", [&] {
        return scene::Tileset::grid(atlas, {.cellSize = {kCellSize, kCellSize}, .count = CellCount},
                                    std::move(properties));
    });
    if (!atlas.isLoaded() || !tileset.isLoaded() || !mountains.isLoaded() || !hills.isLoaded() ||
        !pines.isLoaded() || !sky.isLoaded()) {
        return 1; // the registry logged why
    }

    scene::Scene& level = app.scenes().create("level");
    // Pixel art: sprites and cameras on whole art pixels, and the zoom in whole pixel steps.
    level.world().insertResource<scene::PixelSnap>(scene::PixelSnap{.pixelsPerUnit = kPixelsPerUnit});

    Game game;
    game.autoplay = autoplay;
    buildTiles(level, tileset, game);
    buildCoins(level, tileset.get(), game);

    // The hero stands on the first column of ground; the flag at the end.
    game.spawn = {2.5F, static_cast<f32>(groundTop(2)) + 0.5F};
    game.hero = addSprite(level, tileset.get(), HeroCell, game.spawn, Vec2{1.0F}, kHeroLayer);
    level.add<Hero>(game.hero);
    level.add<scene::Collider>(game.hero, scene::Collider{.size = {0.7F, 0.9F}, .offset = {0.0F, -0.05F}});
    const f32 flagTop = static_cast<f32>(groundTop(kFlagColumn));
    game.flag = addSprite(level, tileset.get(), FlagCell,
                          {static_cast<f32>(kFlagColumn) + 0.5F, flagTop + 1.0F}, Vec2{2.0F}, kCoinLayer);

    // The background: a sky that stays where it is on the screen (a factor of 0), then three layers that
    // scroll slower the farther they are. Their strips hang from their root, so they sit on y = originY.
    {
        const ecs::Entity root = level.spawn();
        level.add<scene::Transform>(root);
        level.add<scene::ParallaxLayer>(root, scene::ParallaxLayer{.factor = {0.0F, 0.0F}});
        const ecs::Entity picture = level.spawn();
        scene::SpriteRenderer sprite;
        sprite.texture = sky;
        sprite.size = {kViewHeight * 2.5F, kViewHeight + 2.0F};
        sprite.layer = kSkyLayer;
        level.add<scene::Transform>(picture);
        level.add<scene::SpriteRenderer>(picture, sprite);
        scene::setParent(level.world(), picture, root);
    }
    addStripLayer(level, mountains, static_cast<f32>(kMountainHeight) / kPixelsPerUnit, 0.1F, 0.0F,
                  kMountainLayer);
    addStripLayer(level, hills, static_cast<f32>(kHillHeight) / kPixelsPerUnit, 0.3F, 0.0F, kHillLayer);
    addStripLayer(level, pines, static_cast<f32>(kPineHeight) / kPixelsPerUnit, 0.6F, 1.0F, kPineLayer);

    // The camera: the only entity with a Camera. It rides a shot, which follows the hero; a second shot is
    // the flag, closer. Shots have a Transform and a CameraZoom, no Camera, so they are not drawn.
    constexpr scene::CameraZoom kZoomLimits{.min = 1.0F, .max = 3.0F, .smoothTime = 0.15F};
    game.heroShot = level.spawn();
    level.add<scene::Transform>(game.heroShot, scene::Transform{.position = {game.spawn, 0.0F}});
    level.add<scene::CameraFollow>(game.heroShot, scene::CameraFollow{.target = game.hero,
                                                                      .offset = {0.0F, 1.0F},
                                                                      .smoothTime = 0.2F,
                                                                      .deadZone = {1.5F, 1.0F},
                                                                      .lookAhead = 2.5F});
    level.add<scene::CameraZoom>(game.heroShot, kZoomLimits);
    game.flagShot = level.spawn();
    level.add<scene::Transform>(
        game.flagShot, scene::Transform{.position = {static_cast<f32>(kFlagColumn), flagTop + 2.0F, 0.0F}});
    level.add<scene::CameraZoom>(game.flagShot,
                                 scene::CameraZoom{.zoom = 2.0F, .min = 1.0F, .max = 3.0F, .current = 2.0F});

    game.camera = level.spawn();
    level.add<scene::Transform>(game.camera, scene::Transform{.position = {game.spawn, 0.0F}});
    level.add<scene::Camera>(game.camera,
                             scene::Camera{.projection = scene::Orthographic{.height = kViewHeight},
                                           .clearColor = {.r = 0.30F, .g = 0.48F, .b = 0.72F, .a = 1.0F}});
    level.add<scene::CameraLimits>(
        game.camera,
        scene::CameraLimits{.min = {0.0F, 0.0F}, .max = {static_cast<f32>(kLevelWidth), kLevelHeight}});
    level.add<scene::CameraZoom>(
        game.camera, scene::CameraZoom{.min = 1.0F, .max = 3.0F, .smoothTime = 0.15F, .wholePixels = true});
    level.add<scene::CameraBlend>(game.camera, scene::CameraBlend{.to = game.heroShot, .duration = 0.0F});

    level.world().insertResource<Game>(game);
    level.systems()
        .add(ecs::Phase::Update, "move_hero", moveHero)
        .writes<Hero>()
        .writes<scene::Transform>()
        .reads<scene::Collider>()
        .reads<scene::Tilemap>()
        .reads<scene::TilemapRenderer>()
        .reads<scene::GlobalTransform>()
        .writesResource<Game>()
        .readsResource<platform::Input>()
        .readsResource<scene::Time>();
    level.systems()
        .add(ecs::Phase::Update, "collect", collect)
        .reads<scene::Transform>()
        .reads<Hero>()
        .reads<Coin>()
        .writesResource<Game>()
        .after("move_hero");

    f32 sinceTitle = 0.0F;
    u32 frame = 0;
    bool wasOnFlag = false;
    const int exitCode =
        app.run(level, {.update = [&](engine::App& running, f32 deltaSeconds) {
                    const auto& input = running.input();
                    if (input.wasPressed(platform::Key::Escape)) {
                        running.quit();
                    }
                    Game& state = level.world().resource<Game>();
                    ++frame;
                    if (input.wasPressed(platform::Key::R)) {
                        respawn(level, state);
                    }
                    // F and the flag switch shots; the autoplay does the same on a timer.
                    bool toggle = input.wasPressed(platform::Key::F);
                    if (state.autoplay && (frame == 60 || frame == 100)) {
                        toggle = true;
                    }
                    if (toggle) {
                        state.onFlagShot = !state.onFlagShot;
                    }
                    if (state.onFlagShot != wasOnFlag) {
                        wasOnFlag = state.onFlagShot;
                        blendTo(level, state, wasOnFlag ? state.flagShot : state.heroShot, 1.2F);
                    }
                    // Z and X zoom the hero's shot, a whole step at a time.
                    auto& zoom = level.world().get<scene::CameraZoom>(state.heroShot);
                    if (input.wasPressed(platform::Key::Z)) {
                        zoom.zoom = std::clamp(std::round(zoom.zoom) + 1.0F, zoom.min, zoom.max);
                    }
                    if (input.wasPressed(platform::Key::X)) {
                        zoom.zoom = std::clamp(std::round(zoom.zoom) - 1.0F, zoom.min, zoom.max);
                    }
                    sinceTitle += deltaSeconds;
                    if (sinceTitle >= 0.5F) {
                        sinceTitle = 0.0F;
                        running.window().setTitle(std::format(
                            "Teserra platformer - coins {} / {} - zoom {:.0f}x - {:.0f} FPS", state.coins,
                            state.totalCoins, zoom.zoom, running.frameTimer().fps()));
                    }
                }});
    log::flush();
    return exitCode;
}
