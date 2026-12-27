#include <teserra/editor/tile_tool.hpp>

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/tile_edits.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace teserra::editor {

namespace {

// The gesture keys of strokes start here, apart from the inspector's and the transform drags'.
constexpr u64 kStrokeKeys = u64{0x7115} << 48U;

// The world corners of the box of `cell`.
std::array<Vec2, 4> cellCorners(const scene::Tilemap& map, const Mat4& toWorld, IVec2 cell) noexcept {
    const scene::TileBox box = map.tileBox(cell);
    const auto at = [&](Vec2 local) { return Vec2{toWorld * Vec4{local, 0.0F, 1.0F}}; };
    return {at(box.min), at({box.max.x, box.min.y}), at(box.max), at({box.min.x, box.max.y})};
}

void outline(renderer::DebugDrawList& lines, const std::array<Vec2, 4>& corners, const Color& color) {
    for (usize index = 0; index < corners.size(); ++index) {
        lines.line({corners[index], 0.0F}, {corners[(index + 1) % corners.size()], 0.0F}, color);
    }
}

void report(const Result<void>& result) {
    if (!result) {
        TESERRA_LOG_WARN(LogCategory::App, "The tiles cannot be painted: {}", result.error());
    }
}

} // namespace

IVec2 tileCellAt(const scene::Tilemap& map, const Mat4& toWorld, Vec2 world) noexcept {
    const Vec2 local{math::inverse(toWorld) * Vec4{world, 0.0F, 1.0F}};
    return map.tileCoordAt(local);
}

scene::TileRect tileCellsIn(const scene::Tilemap& map, const Mat4& toWorld, const Aabb& visible) noexcept {
    IVec2 low{std::numeric_limits<i32>::max()};
    IVec2 high{std::numeric_limits<i32>::lowest()};
    for (const Vec2 corner : {Vec2{visible.min}, Vec2{visible.max.x, visible.min.y}, Vec2{visible.max},
                              Vec2{visible.min.x, visible.max.y}}) {
        const IVec2 cell = tileCellAt(map, toWorld, corner);
        low = IVec2{std::min(low.x, cell.x), std::min(low.y, cell.y)};
        high = IVec2{std::max(high.x, cell.x), std::max(high.y, cell.y)};
    }
    // A turned or staggered grid reaches a cell past the corners' cells at its edges.
    return scene::TileRect{.min = low - IVec2{1}, .max = high + IVec2{1}};
}

Mat4 tilemapToWorld(ecs::World& world, ecs::Entity map) noexcept {
    if (const auto* global = world.tryGet<scene::GlobalTransform>(map)) {
        return global->matrix;
    }
    if (const auto* local = world.tryGet<scene::Transform>(map)) {
        return local->matrix();
    }
    return Mat4{1.0F};
}

void TileTool::setMap(u64 id) noexcept {
    if (id != m_map) {
        m_map = id;
        m_layer = 0;
        m_last.reset();
        m_start.reset();
    }
}

std::optional<ecs::Entity> TileTool::mapEntity(Document& document) const {
    if (m_map == 0) {
        return std::nullopt;
    }
    const ecs::Entity entity = document.entity(m_map);
    ecs::World& world = document.world();
    if (entity.isNull() || !world.isAlive(entity) || !world.has<scene::Tilemap>(entity)) {
        return std::nullopt;
    }
    return entity;
}

const scene::Tileset* TileTool::tileset(Document& document) const {
    const std::optional<ecs::Entity> entity = mapEntity(document);
    const auto* renderer = entity ? document.world().tryGet<scene::TilemapRenderer>(*entity) : nullptr;
    return renderer != nullptr && renderer->tileset.isLoaded() ? &renderer->tileset.get() : nullptr;
}

scene::TileBrush TileTool::brushOf(const TileChoice& choice, const scene::Tileset* tileset) noexcept {
    if (choice.terrain) {
        if (tileset == nullptr || *choice.terrain >= tileset->terrains().size()) {
            return scene::TileBrush{};
        }
        return scene::TileBrush{.terrain = &tileset->terrains()[*choice.terrain]};
    }
    return scene::TileBrush{.tile = choice.tile};
}

bool TileTool::takesPointer(Document& document) const {
    if (!m_kind) {
        return false;
    }
    const std::optional<ecs::Entity> entity = mapEntity(document);
    return entity && m_layer < document.world().get<scene::Tilemap>(*entity).layers.size();
}

void TileTool::pointer(Document& document, const ViewPointer& pointer) {
    const std::optional<ecs::Entity> entity = mapEntity(document);
    if (!entity || !m_kind) {
        return;
    }
    const scene::Tilemap& map = document.world().get<scene::Tilemap>(*entity);
    const Mat4 toWorld = tilemapToWorld(document.world(), *entity);
    const IVec2 cell = tileCellAt(map, toWorld, pointer.world);
    m_hovered = pointer.over || pointer.down ? std::optional<IVec2>(cell) : std::nullopt;

    const scene::Tileset* set = tileset(document);
    const std::span<const scene::Terrain> terrains =
        set != nullptr ? set->terrains() : std::span<const scene::Terrain>{};
    const TileTarget target{.map = *entity, .layer = m_layer, .terrains = terrains};
    const scene::TileBrush brush =
        *m_kind == TileToolKind::Erase ? scene::TileBrush{} : brushOf(m_choice, set);

    switch (*m_kind) {
        case TileToolKind::Paint:
        case TileToolKind::Erase:
            if (pointer.pressed) {
                ++m_strokes;
                m_last = cell;
                report(paintTiles(document, target, cell, cell, brush,
                                  kStrokeKeys ^ (m_map << 16U) ^ m_strokes));
            } else if (pointer.down && m_last && *m_last != cell) {
                report(paintTiles(document, target, *m_last, cell, brush,
                                  kStrokeKeys ^ (m_map << 16U) ^ m_strokes));
                m_last = cell;
            }
            if (pointer.released) {
                m_last.reset();
                document.closeGesture();
            }
            break;
        case TileToolKind::Rectangle:
            if (pointer.pressed) {
                m_start = cell;
            }
            if (pointer.released && m_start) {
                report(paintTileRect(document, target, scene::TileRect::between(*m_start, cell), brush));
                m_start.reset();
            }
            break;
        case TileToolKind::Fill:
            if (pointer.pressed) {
                report(fillTiles(document, target, cell, tileCellsIn(map, toWorld, pointer.visible), brush));
            }
            break;
        case TileToolKind::Pick:
            if (pointer.pressed && m_layer < map.layers.size()) {
                const scene::TileId tile = map.layers[m_layer].tile(cell);
                const auto found = std::ranges::find_if(
                    terrains, [tile](const scene::Terrain& terrain) { return terrain.contains(tile); });
                m_choice =
                    found != terrains.end()
                        ? TileChoice{.tile = tile, .terrain = static_cast<usize>(found - terrains.begin())}
                        : TileChoice{.tile = tile};
                m_kind = tile == scene::kNoTile ? TileToolKind::Erase : TileToolKind::Paint;
            }
            break;
    }
}

void TileTool::draw(Document& document, renderer::DebugDrawList& lines,
                    const ViewPointer& /*pointer*/) const {
    const std::optional<ecs::Entity> entity = mapEntity(document);
    if (!entity || !m_hovered) {
        return;
    }
    const scene::Tilemap& map = document.world().get<scene::Tilemap>(*entity);
    const Mat4 toWorld = tilemapToWorld(document.world(), *entity);
    const Color color = m_kind == TileToolKind::Erase ? Color{.r = 0.9F, .g = 0.3F, .b = 0.25F, .a = 1.0F}
                                                      : Color{.r = 0.95F, .g = 0.57F, .b = 0.11F, .a = 1.0F};
    if (m_start) {
        const scene::TileRect area = scene::TileRect::between(*m_start, *m_hovered);
        const std::array<Vec2, 4> low = cellCorners(map, toWorld, area.min);
        const std::array<Vec2, 4> high = cellCorners(map, toWorld, area.max);
        const std::array<Vec2, 4> corners{low[0], Vec2{high[1].x, low[1].y}, high[2],
                                          Vec2{low[3].x, high[3].y}};
        outline(lines, corners, color);
        return;
    }
    outline(lines, cellCorners(map, toWorld, *m_hovered), color);
}

} // namespace teserra::editor
