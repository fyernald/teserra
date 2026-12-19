// Navigation: 500 agents, each with a target of its own, cross a city of blocks while gates slide through
// its streets (#586). Every agent follows its own way (PathFollower), searched on the job system through one
// PathQueue, keeps apart from the others (CrowdGrid) and slides along the walls (moveAgainstTiles()). Each
// step of a gate changes the grid, so every agent searches again; the queue spreads those searches over a
// few frames while the agents keep their old ways. An agent at its target picks another one.
//
//   teserra_navigation                                     500 agents until Escape or close
//   teserra_navigation --agents 2000                       another count
//   teserra_navigation --frames 120 --hidden-window        smoke run
//
// Keys: G stops and starts the gates, P shows the ways of the first agents, Escape quits. The title shows
// the agents, what the navigation system took on the frame's thread (the mean of the last half second and
// the most of it), the searches a second and the FPS; the same numbers for the whole run are logged at the
// end. Vsync is off, so the FPS counter shows what the machine can do.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/job_system.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/rhi/sampler.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/crowd.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/path_debug.hpp>
#include <teserra/scene/path_follower.hpp>
#include <teserra/scene/path_queue.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;

namespace {

// The city: a border, 7 x 4 blocks of 4 x 3 cells and streets 4 cells wide between them, one cell a world
// unit.
constexpr IVec2 kMapSize{64, 36};
constexpr IVec2 kFirstBlock{6, 6};
constexpr IVec2 kBlockSize{4, 3};
constexpr IVec2 kBlockStep{8, 7};
constexpr IVec2 kBlockCount{7, 4};

constexpr u32 kDefaultAgents = 500;
constexpr f32 kAgentRadius = 0.3F;
constexpr f32 kMinSpeed = 2.5F;
constexpr f32 kMaxSpeed = 4.0F;
// How long a gate waits between two steps of a cell.
constexpr f32 kGateStepSeconds = 0.4F;
// Searches started a frame at most: a change of the grid that sends every agent searching again is spread
// over a few frames.
constexpr usize kMaxBatch = 128;
// The ways drawn with P.
constexpr usize kDrawnWays = 16;
constexpr f32 kTitleIntervalSeconds = 0.5F;

constexpr u32 kCellPixels = 16;
enum Cell : u8 {
    WallCell,
    GateCell,
    CellCount
};
constexpr scene::TileId kWallTile = WallCell + 1;
constexpr scene::TileId kGateTile = GateCell + 1;

// A bar of tiles that slides one cell at a time back and forth between two places along `step`.
struct Gate {
    IVec2 first{0};      // the first cell of the bar where it is now
    IVec2 length{1};     // its cells along x and y
    IVec2 step{0};       // one move
    i32 travel = 0;      // the steps between its two ends
    i32 at = 0;          // the steps from the first end
    bool forward = true; // toward the second end
};

// An agent's own state: its way, how fast it walks and how it moved last frame.
struct Agent {
    scene::PathFollower follower;
    f32 speed = kMinSpeed;
    Vec2 velocity{0.0F};
};

// What one agent wants this frame, from its way and from the crowd around it.
struct Wish {
    Vec2 desired{0.0F}; // the way's direction, at most 1 long
    Vec2 heading{0.0F}; // after avoidance
    Vec2 push{0.0F};    // out of its neighbors
};

// The navigation of the whole city: the grid the gates change, the queue every agent searches through and
// the crowd that keeps them apart. A resource of the level.
struct City {
    ecs::Entity map{};
    scene::NavGrid grid;
    scene::PathQueue queue{{.maxBatch = kMaxBatch}};
    scene::CrowdGrid crowd;
    std::vector<Wish> wishes;
    std::vector<Gate> gates;
    Random random{586};
    f32 sinceGateStep = 0.0F;
    bool gatesMoving = true;
    bool gatesMoved = false;
    bool drawWays = false;
};

// What the navigation system costs on the frame's thread, over the last title interval and over the run.
struct NavStats {
    f64 intervalSeconds = 0.0;
    f64 intervalWorst = 0.0;
    u32 intervalFrames = 0;
    u32 intervalSearches = 0;
    f64 runSeconds = 0.0;
    f64 runWorst = 0.0;
    u64 runFrames = 0;
    u64 runSearches = 0;

    void add(f64 seconds, u32 searches) noexcept {
        intervalSeconds += seconds;
        intervalWorst = std::max(intervalWorst, seconds);
        ++intervalFrames;
        intervalSearches += searches;
        runSeconds += seconds;
        runWorst = std::max(runWorst, seconds);
        ++runFrames;
        runSearches += searches;
    }
};

// The value of `--agents N`, or the default.
u32 agentCountArgument(const engine::CommandLine& args) {
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) ==
            "--agents") { // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const std::string_view value =
                args.argv[i + 1]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            u32 count = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
            if (error == std::errc{} && end == value.data() + value.size() && count > 0) {
                return count;
            }
            TESERRA_LOG_WARN(LogCategory::App, "--agents needs a positive number, not '{}'; using {}", value,
                             kDefaultAgents);
        }
    }
    return kDefaultAgents;
}

using Texel = std::array<u8, 4>;

// The texels of a `size` image, top row first, from texel(x, y).
template <typename F>
std::vector<std::byte> paint(UVec2 size, F&& texel) {
    std::vector<std::byte> texels;
    texels.reserve(usize{size.x} * size.y * 4);
    for (u32 y = 0; y < size.y; ++y) {
        for (u32 x = 0; x < size.x; ++x) {
            for (const u8 channel : texel(x, y)) {
                texels.push_back(static_cast<std::byte>(channel));
            }
        }
    }
    return texels;
}

// A texel of the tile atlas: stone walls with a darker edge, and gates in amber and black stripes.
Texel atlasTexel(u32 x, u32 y) {
    const u32 cell = x / kCellPixels;
    const u32 u = x % kCellPixels;
    const bool edge = u == 0 || y == 0 || u == kCellPixels - 1 || y == kCellPixels - 1;
    if (cell == WallCell) {
        return edge ? Texel{54, 58, 72, 255} : Texel{92, 98, 118, 255};
    }
    const bool stripe = ((u + y) / 4) % 2 == 0;
    return edge ? Texel{40, 30, 12, 255} : stripe ? Texel{236, 172, 46, 255} : Texel{44, 36, 20, 255};
}

// A white disc with a soft edge, which each agent tints.
Texel discTexel(u32 x, u32 y) {
    constexpr f32 kCenter = (kCellPixels - 1) * 0.5F;
    const f32 distance = std::hypot(static_cast<f32>(x) - kCenter, static_cast<f32>(y) - kCenter) / kCenter;
    const f32 alpha = std::clamp((1.0F - distance) * 4.0F, 0.0F, 1.0F);
    return {255, 255, 255, static_cast<u8>(std::lround(alpha * 255.0F))};
}

// A saturated color of hue `hue` (0 to 1).
Color hueColor(f32 hue) {
    const auto channel = [&](f32 offset) {
        return std::clamp(std::abs(std::fmod((hue * 6.0F) + offset, 6.0F) - 3.0F) - 1.0F, 0.0F, 1.0F);
    };
    return {.r = channel(0.0F), .g = channel(4.0F), .b = channel(2.0F), .a = 1.0F};
}

assets::Asset<renderer::Texture> makeTexture(engine::App& app, std::string_view path, UVec2 size,
                                             const std::vector<std::byte>& texels, std::string_view name) {
    rhi::Device& device = app.device();
    return app.assets().load<renderer::Texture>(
        path, [&] { return renderer::Texture::create(device, size, texels, rhi::Format::Rgba8Srgb, name); });
}

// Sets the tiles of `gate` where it is now to `tile`, and the grid's cells to blocked or free with them.
void placeGate(scene::TilemapLayer& walls, scene::NavGrid& grid, const Gate& gate, scene::TileId tile) {
    for (i32 y = 0; y < gate.length.y; ++y) {
        for (i32 x = 0; x < gate.length.x; ++x) {
            const IVec2 cell = gate.first + IVec2{x, y};
            walls.setTile(cell, tile);
            grid.setBlocked(cell, tile != scene::kNoTile);
        }
    }
}

// The streets' gates: a bar across every other street between two columns of blocks, sliding along it from
// the lowest row of blocks to the highest, and one across every other street between two rows, sliding
// from the leftmost column of blocks to the rightmost. Their starts are spread along their ways.
std::vector<Gate> cityGates() {
    std::vector<Gate> gates;
    const i32 street = kBlockStep.x - kBlockSize.x;
    for (i32 column = 0; column + 1 < kBlockCount.x; column += 2) {
        const i32 travel = (kBlockStep.y * (kBlockCount.y - 1)) + kBlockSize.y - 1;
        gates.push_back({.first = {kFirstBlock.x + (kBlockStep.x * column) + kBlockSize.x, kFirstBlock.y},
                         .length = {street, 1},
                         .step = {0, 1},
                         .travel = travel,
                         .at = (column * 7) % travel});
    }
    for (i32 row = 0; row + 1 < kBlockCount.y; row += 2) {
        const i32 travel = (kBlockStep.x * (kBlockCount.x - 1)) + kBlockSize.x - 1;
        gates.push_back({.first = {kFirstBlock.x, kFirstBlock.y + (kBlockStep.y * row) + kBlockSize.y},
                         .length = {1, kBlockStep.y - kBlockSize.y},
                         .step = {1, 0},
                         .travel = travel,
                         .at = (row * 11) % travel});
    }
    for (Gate& gate : gates) {
        gate.first += gate.step * gate.at;
    }
    return gates;
}

// The border and the blocks, as tiles of `walls` and blocked cells of a grid of the same size.
scene::NavGrid buildCity(scene::TilemapLayer& walls) {
    scene::NavGrid grid(static_cast<u32>(kMapSize.x), static_cast<u32>(kMapSize.y));
    const auto wall = [&](IVec2 cell) {
        walls.setTile(cell, kWallTile);
        grid.setBlocked(cell);
    };
    for (i32 x = 0; x < kMapSize.x; ++x) {
        wall({x, 0});
        wall({x, kMapSize.y - 1});
    }
    for (i32 y = 0; y < kMapSize.y; ++y) {
        wall({0, y});
        wall({kMapSize.x - 1, y});
    }
    for (i32 row = 0; row < kBlockCount.y; ++row) {
        for (i32 column = 0; column < kBlockCount.x; ++column) {
            const IVec2 corner = kFirstBlock + (kBlockStep * IVec2{column, row});
            for (i32 y = 0; y < kBlockSize.y; ++y) {
                for (i32 x = 0; x < kBlockSize.x; ++x) {
                    wall(corner + IVec2{x, y});
                }
            }
        }
    }
    return grid;
}

// A random free cell's center: a new target, or a place to start.
Vec2 freePlace(const scene::NavGrid& grid, Random& random) {
    while (true) {
        const IVec2 cell{random.range(1, kMapSize.x - 2), random.range(1, kMapSize.y - 2)};
        if (!grid.blocked(cell)) {
            return grid.centerOf(cell);
        }
    }
}

Aabb agentBox(Vec2 position) {
    return {.min = Vec3{position - Vec2{kAgentRadius}, 0.0F},
            .max = Vec3{position + Vec2{kAgentRadius}, 0.0F}};
}

// Every kGateStepSeconds each gate moves a cell, turning at its ends: one change of the grid for all of them.
void moveGates(ecs::SystemContext& ctx) {
    City& city = ctx.resource<City>();
    city.gatesMoved = false;
    if (!city.gatesMoving) {
        return;
    }
    city.sinceGateStep += ctx.resource<const scene::Time>().deltaSeconds();
    if (city.sinceGateStep < kGateStepSeconds) {
        return;
    }
    city.sinceGateStep = std::fmod(city.sinceGateStep, kGateStepSeconds);
    scene::Tilemap* map = ctx.tryGet<scene::Tilemap>(city.map);
    scene::TilemapLayer* walls = map != nullptr ? map->findLayer("walls") : nullptr;
    TESERRA_ASSERT(walls != nullptr, "the city's map has a walls layer");
    // All of them leave their cells before any takes new ones: two gates may share a crossing.
    for (const Gate& gate : city.gates) {
        placeGate(*walls, city.grid, gate, scene::kNoTile);
    }
    for (Gate& gate : city.gates) {
        if ((gate.forward && gate.at == gate.travel) || (!gate.forward && gate.at == 0)) {
            gate.forward = !gate.forward;
        }
        const i32 by = gate.forward ? 1 : -1;
        gate.at += by;
        gate.first += gate.step * by;
    }
    for (const Gate& gate : city.gates) {
        placeGate(*walls, city.grid, gate, kGateTile);
    }
    city.gatesMoved = true;
}

// Every agent: its way's velocity, avoidance of the others on the workers, then a move against the walls;
// then the queue starts the searches asked for. A gate that stepped onto an agent pushes it out first.
void navigate(ecs::SystemContext& ctx) {
    const auto started = std::chrono::steady_clock::now();
    City& city = ctx.resource<City>();
    const f32 dt = std::min(ctx.resource<const scene::Time>().deltaSeconds(), 1.0F / 30.0F);
    const scene::Tilemap* map = ctx.tryGet<const scene::Tilemap>(city.map);
    const scene::TilemapLayer* walls = map != nullptr ? map->findLayer("walls") : nullptr;
    TESERRA_ASSERT(walls != nullptr, "the city's map has a walls layer");
    const scene::TilemapQuery query(*map, Mat4{1.0F}); // the map stands at the origin
    constexpr scene::AnyTileBlocks kSolid;

    auto agents = ctx.view<scene::Transform, Agent>();
    city.crowd.clear();
    city.wishes.clear();
    u32 searches = 0;
    for (auto [entity, transform, agent] : agents) {
        Vec2 at = transform.position2D();
        if (city.gatesMoved) {
            if (const std::optional<Vec2> out =
                    scene::pushOutOfTiles(query, *walls, kSolid, agentBox(at), 1.5F)) {
                at += *out;
                transform.setPosition2D(at);
            }
        }
        scene::PathFollower& follower = agent.follower;
        if (follower.status() == scene::PathStatus::Arrived ||
            follower.status() == scene::PathStatus::Unreachable) {
            follower.stop();
            follower.setTarget(freePlace(city.grid, city.random));
        }
        const u32 before = follower.searchCount();
        const Vec2 velocity = follower.update(city.queue, city.grid, at, agent.speed, dt);
        searches += follower.searchCount() - before;
        city.crowd.add({.position = at, .radius = kAgentRadius, .velocity = agent.velocity});
        city.wishes.push_back({.desired = velocity / agent.speed});
    }
    city.crowd.build(kAgentRadius * 4.0F);
    // Avoidance only reads the crowd, so it runs on the workers. Agents going all ways do not flock.
    constexpr scene::CrowdSteering kSteering{.alignment = 0.0F, .cohesion = 0.0F};
    const auto steer = [&](usize first, usize last) {
        for (usize i = first; i < last; ++i) {
            Wish& wish = city.wishes[i];
            const auto index = static_cast<u32>(i);
            if (math::dot(wish.desired, wish.desired) > 0.0F) {
                wish.heading = city.crowd.steer(index, wish.desired, kSteering);
            }
            wish.push = city.crowd.separation(index);
        }
    };
    if (JobSystem* jobs = ctx.jobs()) {
        jobs->parallelFor(0, city.wishes.size(), 128, steer);
    } else {
        steer(0, city.wishes.size());
    }
    usize index = 0;
    for (auto [entity, transform, agent] : agents) {
        const Wish& wish = city.wishes[index++];
        const Vec2 at = transform.position2D();
        const Vec2 delta = (wish.heading * agent.speed * dt) + wish.push;
        const scene::MoveResult moved = scene::moveAgainstTiles(query, *walls, kSolid, agentBox(at), delta);
        agent.velocity = dt > 0.0F ? moved.moved / dt : Vec2{0.0F};
        transform.setPosition2D(at + moved.moved);
    }
    city.queue.update(city.grid, ctx.jobs());

    if (auto* draw = city.drawWays ? ctx.tryResource<renderer::DebugDrawList>() : nullptr) {
        usize drawn = 0;
        for (auto [entity, transform, agent] : agents) {
            if (drawn++ == kDrawnWays) {
                break;
            }
            scene::drawPath(*draw, agent.follower, transform.position2D(), {.z = 0.5F});
        }
    }
    const std::chrono::duration<f64> took = std::chrono::steady_clock::now() - started;
    ctx.resource<NavStats>().add(took.count(), searches);
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    engine::App app{{
        .title = "Teserra navigation",
        .windowSize = {1280, 720},
        .vsync = false,
        .spritePass = {.filter = rhi::Filter::Nearest},
        .args = {argc, argv},
    }};
    if (!app.isInitialized()) {
        return 1;
    }
    const u32 agentCount = agentCountArgument({argc, argv});

    const assets::Asset<renderer::Texture> atlas =
        makeTexture(app, "game://atlas", {kCellPixels * CellCount, kCellPixels},
                    paint({kCellPixels * CellCount, kCellPixels}, atlasTexel), "Atlas");
    const assets::Asset<renderer::Texture> disc = makeTexture(
        app, "game://disc", {kCellPixels, kCellPixels}, paint({kCellPixels, kCellPixels}, discTexel), "Disc");
    std::vector<scene::TileProperties> properties(CellCount);
    for (scene::TileProperties& cell : properties) {
        cell.solid = true;
    }
    const assets::Asset<scene::Tileset> tileset = app.assets().load<scene::Tileset>("game://tileset", [&] {
        return scene::Tileset::grid(atlas, {.cellSize = {kCellPixels, kCellPixels}, .count = CellCount},
                                    std::move(properties));
    });
    if (!atlas.isLoaded() || !disc.isLoaded() || !tileset.isLoaded()) {
        return 1; // the registry logged why
    }

    scene::Scene& level = app.scenes().create("level");
    // The city lives in the level from the start: its queue waits for the workers and does not move.
    City& city = level.world().insertResource<City>();
    scene::Tilemap map;
    scene::TilemapLayer& walls = map.addLayer("walls");
    city.grid = buildCity(walls);
    city.gates = cityGates();
    for (const Gate& gate : city.gates) {
        placeGate(walls, city.grid, gate, kGateTile);
    }
    city.map = level.spawn();
    level.add<scene::Transform>(city.map);
    level.add<scene::Tilemap>(city.map, std::move(map));
    level.add<scene::TilemapRenderer>(city.map, scene::TilemapRenderer{.tileset = tileset});

    // The agents start anywhere free, each with a target of its own, a speed and a color.
    for (u32 i = 0; i < agentCount; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<scene::Transform>(entity,
                                    scene::Transform{.position = {freePlace(city.grid, city.random), 0.0F}});
        Agent agent{.follower = scene::PathFollower({.waypointRadius = 0.4F, .arriveRadius = 0.3F}),
                    .speed = city.random.range(kMinSpeed, kMaxSpeed)};
        agent.follower.setTarget(freePlace(city.grid, city.random));
        level.add<Agent>(entity, std::move(agent));
        scene::SpriteRenderer sprite;
        sprite.texture = disc;
        sprite.size = Vec2{kAgentRadius * 2.0F};
        sprite.tint = hueColor(city.random.nextFloat());
        sprite.layer = 1;
        level.add<scene::SpriteRenderer>(entity, sprite);
    }

    const ecs::Entity camera = level.spawn();
    level.add<scene::Transform>(camera, scene::Transform{.position = {Vec2{kMapSize} * 0.5F, 0.0F}});
    level.add<scene::Camera>(
        camera, scene::Camera{.projection = scene::Orthographic{.height = static_cast<f32>(kMapSize.y)},
                              .clearColor = {.r = 0.12F, .g = 0.13F, .b = 0.16F, .a = 1.0F}});

    level.world().insertResource<NavStats>(NavStats{});
    level.systems()
        .add(ecs::Phase::Update, "move_gates", moveGates)
        .writes<scene::Tilemap>()
        .writesResource<City>()
        .readsResource<scene::Time>();
    level.systems()
        .add(ecs::Phase::Update, "navigate", navigate)
        .writes<scene::Transform>()
        .writes<Agent>()
        .reads<scene::Tilemap>()
        .writesResource<City>()
        .writesResource<NavStats>()
        .writesResource<renderer::DebugDrawList>()
        .readsResource<scene::Time>()
        .after("move_gates");

    f32 sinceTitle = 0.0F;
    const int exitCode =
        app.run(level, {.update = [&](engine::App& running, f32 deltaSeconds) {
                    const auto& input = running.input();
                    if (input.wasPressed(platform::Key::Escape)) {
                        running.quit();
                    }
                    City& state = level.world().resource<City>();
                    if (input.wasPressed(platform::Key::G)) {
                        state.gatesMoving = !state.gatesMoving;
                    }
                    if (input.wasPressed(platform::Key::P)) {
                        state.drawWays = !state.drawWays;
                    }
                    sinceTitle += deltaSeconds;
                    NavStats& stats = level.world().resource<NavStats>();
                    if (sinceTitle < kTitleIntervalSeconds || stats.intervalFrames == 0) {
                        return;
                    }
                    running.window().setTitle(std::format(
                        "Teserra navigation - {} agents - navigation {:.2f} ms (most {:.2f}) "
                        "- {:.0f} searches/s - {:.0f} FPS{}",
                        agentCount, stats.intervalSeconds * 1000.0 / stats.intervalFrames,
                        stats.intervalWorst * 1000.0, static_cast<f32>(stats.intervalSearches) / sinceTitle,
                        running.frameTimer().fps(), state.gatesMoving ? "" : " - gates stopped"));
                    sinceTitle = 0.0F;
                    stats.intervalSeconds = 0.0;
                    stats.intervalWorst = 0.0;
                    stats.intervalFrames = 0;
                    stats.intervalSearches = 0;
                }});
    const NavStats& stats = level.world().resource<NavStats>();
    if (stats.runFrames > 0) {
        TESERRA_LOG_INFO(
            LogCategory::App,
            "{} agents, {} frames: navigation took {:.3f} ms a frame on average and {:.3f} ms at most, "
            "{} searches",
            agentCount, stats.runFrames, stats.runSeconds * 1000.0 / static_cast<f64>(stats.runFrames),
            stats.runWorst * 1000.0, stats.runSearches);
    }
    log::flush();
    return exitCode;
}
