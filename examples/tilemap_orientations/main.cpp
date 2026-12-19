// Tilemap orientations: four maps made in Tiled, side by side: isometric, staggered, and hexagonal in rows
// and in columns (#588, ADR-0041). Trees and pillars are taller than their cells, and every tile draws over
// the cells behind it. The mouse outlines the cell under it, which the map's point queries find, and the
// title names the map and the cell.
//
//   teserra_tilemap_orientations                                  until Escape or close
//   teserra_tilemap_orientations --frames 120 --hidden-window     smoke run
//
// The maps and their tilesets are in assets/ next to the executable (isometric.tmj, staggered.tmj,
// hexagonal.tmj, hexagon_columns.tmj), loaded as TiledMaps and turned into Tilemaps and Tilesets
// (<teserra/scene/tiled.hpp>) as any orthogonal map is.

#include <teserra/assets/tiled.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tiled.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/view_queries.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

using namespace teserra;

namespace {

// A map of the example and the entity that shows it.
struct ShownMap {
    std::string_view file;
    std::string_view name;
    ecs::Entity entity{};
};

constexpr f32 kGap = 3.0F; // world units between the maps

// The box around every cell's box and art in `size` tiles of `map`, in its local space.
scene::TileBox mapBox(const scene::Tilemap& map, UVec2 size) {
    scene::TileBox all = map.tileBox({0, 0});
    for (i32 y = 0; y < static_cast<i32>(size.y); ++y) {
        for (i32 x = 0; x < static_cast<i32>(size.x); ++x) {
            for (const scene::TileBox box : {map.tileBox({x, y}), map.tileArtBox({x, y})}) {
                all.min = {std::min(all.min.x, box.min.x), std::min(all.min.y, box.min.y)};
                all.max = {std::max(all.max.x, box.max.x), std::max(all.max.y, box.max.y)};
            }
        }
    }
    return all;
}

// The outline of cell `coord`: the rectangle, diamond or hexagon in its box, counterclockwise from the
// bottom.
struct Outline {
    std::array<Vec2, 6> points{};
    usize count = 0;
};

Outline cellOutline(const scene::Tilemap& map, IVec2 coord) {
    const scene::TileBox box = map.tileBox(coord);
    const Vec2 mid = (box.min + box.max) / 2.0F;
    switch (map.grid.orientation) {
        case scene::TileOrientation::Orthogonal:
            return {.points = {box.min, Vec2{box.max.x, box.min.y}, box.max, Vec2{box.min.x, box.max.y}},
                    .count = 4};
        case scene::TileOrientation::Isometric:
        case scene::TileOrientation::Staggered:
            return {.points = {Vec2{mid.x, box.min.y}, Vec2{box.max.x, mid.y}, Vec2{mid.x, box.max.y},
                               Vec2{box.min.x, mid.y}},
                    .count = 4};
        case scene::TileOrientation::Hexagonal:
            break;
    }
    const f32 side = map.grid.hexSideLength / 2.0F;
    if (map.grid.staggerAxis == scene::StaggerAxis::Y) { // pointy top, upright sides
        return {.points = {Vec2{mid.x, box.min.y}, Vec2{box.max.x, mid.y - side},
                           Vec2{box.max.x, mid.y + side}, Vec2{mid.x, box.max.y},
                           Vec2{box.min.x, mid.y + side}, Vec2{box.min.x, mid.y - side}},
                .count = 6};
    }
    return {.points = {Vec2{mid.x - side, box.min.y}, Vec2{mid.x + side, box.min.y}, Vec2{box.max.x, mid.y},
                       Vec2{mid.x + side, box.max.y}, Vec2{mid.x - side, box.max.y}, Vec2{box.min.x, mid.y}},
            .count = 6};
}

// Draws the outline of cell `coord` of `map`, whose local space `toWorld` places in the world.
void outlineCell(renderer::DebugDrawList& debug, const scene::Tilemap& map, const Mat4& toWorld,
                 IVec2 coord) {
    constexpr Color kOutline{.r = 1.0F, .g = 0.9F, .b = 0.3F, .a = 1.0F};
    const Outline outline = cellOutline(map, coord);
    for (usize i = 0; i < outline.count; ++i) {
        const Vec2 from = outline.points[i];
        const Vec2 to = outline.points[(i + 1) % outline.count];
        debug.line(Vec3{toWorld * Vec4{from, 0.0F, 1.0F}}, Vec3{toWorld * Vec4{to, 0.0F, 1.0F}}, kOutline);
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    engine::App app{
        {.title = "Teserra tilemap orientations", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    scene::Scene& level = app.scenes().create("level");

    std::array<ShownMap, 4> maps{{{.file = "isometric.tmj", .name = "isometric"},
                                  {.file = "staggered.tmj", .name = "staggered"},
                                  {.file = "hexagonal.tmj", .name = "hexagonal in rows"},
                                  {.file = "hexagon_columns.tmj", .name = "hexagonal in columns"}}};
    // Two maps a row, each row as tall as its taller map.
    Vec2 cursor{0.0F};
    f32 rowHeight = 0.0F;
    scene::TileBox all{.min = Vec2{0.0F}, .max = Vec2{0.0F}};
    for (usize index = 0; index < maps.size(); ++index) {
        ShownMap& shown = maps[index];
        const assets::Asset<assets::TiledMap> tiled =
            app.assets().load<assets::TiledMap>(std::format("assets://{}", shown.file));
        if (!tiled.isLoaded() || tiled.get().tilesets.empty()) {
            return 1; // the registry logged why
        }
        const assets::TiledTileset& source = tiled.get().tilesets[0];
        // Maps with the same tileset share it.
        const assets::Asset<scene::Tileset> tileset =
            app.assets().load<scene::Tileset>(std::format("game://tilesets/{}", source.name),
                                              [&] { return scene::tilesetFromTiled(source, app.assets()); });
        Result<scene::Tilemap> made = scene::tilemapFromTiled(tiled.get());
        if (!tileset.isLoaded() || !made) {
            TESERRA_LOG_ERROR(LogCategory::App, "Cannot show {}: {}", shown.file,
                              made ? std::string("its tileset did not load")
                                   : std::format("{}", made.error()));
            return 1;
        }
        const scene::TileBox box = mapBox(*made, tiled.get().size);
        const Vec2 size = box.max - box.min;
        if (index % 2 == 0 && index > 0) {
            cursor = {0.0F, cursor.y - rowHeight - kGap};
            rowHeight = 0.0F;
        }
        // The map's box with its top-left corner at the cursor.
        const Vec2 origin = Vec2{cursor.x, cursor.y - size.y} - box.min;
        all.min = {std::min(all.min.x, cursor.x), std::min(all.min.y, cursor.y - size.y)};
        all.max = {std::max(all.max.x, cursor.x + size.x), std::max(all.max.y, cursor.y)};
        cursor.x += size.x + kGap;
        rowHeight = std::max(rowHeight, size.y);

        shown.entity = level.spawn();
        level.add<scene::Transform>(shown.entity, scene::Transform{.position = Vec3{origin, 0.0F}});
        level.add<scene::Tilemap>(shown.entity, std::move(made).value());
        level.add<scene::TilemapRenderer>(shown.entity, scene::TilemapRenderer{.tileset = tileset});
    }

    const ecs::Entity camera = level.spawn();
    const Vec2 center = (all.min + all.max) / 2.0F;
    level.add<scene::Transform>(camera, scene::Transform{.position = Vec3{center, 0.0F}});
    const f32 fitHeight = std::max(all.max.y - all.min.y, (all.max.x - all.min.x) * 9.0F / 16.0F) + kGap;
    level.add<scene::Camera>(camera,
                             scene::Camera{.projection = scene::Orthographic{.height = fitHeight},
                                           .clearColor = {.r = 0.07F, .g = 0.08F, .b = 0.11F, .a = 1.0F}});

    std::string title;
    const int exitCode =
        app.run(level, {.update = [&](engine::App& running, f32 /*deltaSeconds*/) {
                    if (running.input().wasPressed(platform::Key::Escape)) {
                        running.quit();
                    }
                    // The mouse in the pixels of the scene's target, which can differ from the window's.
                    ecs::World& world = level.world();
                    const auto& extraction = world.resource<scene::RenderExtraction>();
                    const UVec2 windowSize = running.window().windowSize();
                    if (windowSize.x == 0 || windowSize.y == 0) {
                        return;
                    }
                    const Vec2 pixel =
                        running.input().mousePosition() * Vec2{extraction.targetSize} / Vec2{windowSize};
                    const std::optional<scene::ViewPoint> hit = scene::viewPointToWorld(extraction, pixel);
                    std::string hovered = "point at a cell";
                    if (hit) {
                        const Vec3 point{hit->world, 0.0F};
                        for (const ShownMap& shown : maps) {
                            const auto& map = world.get<scene::Tilemap>(shown.entity);
                            const Mat4& toWorld = world.get<scene::GlobalTransform>(shown.entity).matrix;
                            const scene::TilemapQuery query(map, toWorld);
                            if (map.layers.empty() || query.tileAt(map.layers[0], point) == scene::kNoTile) {
                                continue;
                            }
                            const IVec2 coord = query.worldToTile(point);
                            hovered = std::format("{}: cell ({}, {})", shown.name, coord.x, coord.y);
                            outlineCell(world.resource<renderer::DebugDrawList>(), map, toWorld, coord);
                        }
                    }
                    std::string next = std::format("Teserra tilemap orientations - {}", hovered);
                    if (next != title) {
                        title = std::move(next);
                        running.window().setTitle(title);
                    }
                }});
    log::flush();
    return exitCode;
}
