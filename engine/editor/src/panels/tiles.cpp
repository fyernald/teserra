#include <teserra/editor/panels/tiles.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/tile_edits.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace teserra::editor {

namespace {

constexpr std::array kKinds{TileToolKind::Paint, TileToolKind::Rectangle, TileToolKind::Fill,
                            TileToolKind::Erase, TileToolKind::Pick};
constexpr std::array<std::string_view, kKinds.size()> kKindLabels{"Paint", "Rectangle", "Fill", "Erase",
                                                                  "Pick"};

// The sides of the terrain grid, row by row from the top; 0 is the middle.
constexpr std::array<u8, 9> kSideBits{scene::neighbor::kNorthWest,
                                      scene::neighbor::kNorth,
                                      scene::neighbor::kNorthEast,
                                      scene::neighbor::kWest,
                                      0,
                                      scene::neighbor::kEast,
                                      scene::neighbor::kSouthWest,
                                      scene::neighbor::kSouth,
                                      scene::neighbor::kSouthEast};

constexpr std::array kShapes{scene::TileShape::Full,      scene::TileShape::HalfBottom,
                             scene::TileShape::HalfTop,   scene::TileShape::HalfLeft,
                             scene::TileShape::HalfRight, scene::TileShape::Slope,
                             scene::TileShape::SlopeLow,  scene::TileShape::SlopeHigh};

// The bits of the neighbors (or corners) a terrain of `kind` is drawn by.
u8 sidesOf(scene::TerrainKind kind) noexcept {
    using namespace scene::neighbor;
    switch (kind) {
        case scene::TerrainKind::Edges:
            return kNorth | kEast | kSouth | kWest;
        case scene::TerrainKind::Blob:
            return 0xFFU;
        case scene::TerrainKind::Corners:
            return kNorthEast | kSouthEast | kSouthWest | kNorthWest;
    }
    return 0;
}

bool endsWith(std::string_view text, std::string_view end) noexcept {
    return text.size() >= end.size() && text.substr(text.size() - end.size()) == end;
}

} // namespace

scene::TileLayout TileGeneration::layout() const {
    if (generator == TileGenerator::Rooms) {
        return scene::roomLayout(area, scene::TileRooms{}, seed).layout;
    }
    scene::TileNoise noise;
    noise.limits.clear();
    const usize count = std::clamp<usize>(kinds, 2, 4);
    for (usize index = 1; index < count; ++index) {
        noise.limits.push_back(static_cast<f32>(index) / static_cast<f32>(count));
    }
    return scene::noiseLayout(area, noise, seed);
}

std::optional<TileChoice> TileGeneration::brushFor(usize kind, const scene::Tileset* tileset) const {
    if (kind < brushes.size() && brushes[kind]) {
        return brushes[kind];
    }
    if (tileset != nullptr && kind < tileset->terrains().size()) {
        return TileChoice{.tile = scene::kNoTile, .terrain = kind};
    }
    if (tileset != nullptr && kind < tileset->tileCount()) {
        return TileChoice{.tile = static_cast<scene::TileId>(kind + 1)};
    }
    return std::nullopt;
}

TilesPanel::TilesPanel(assets::MountTable* mounts)
    : m_mounts(mounts), m_connected(true) {
}

TilesPanel::~TilesPanel() = default;

ecs::Entity TilesPanel::kindButton(TileToolKind kind) const noexcept {
    return m_kinds[static_cast<usize>(kind)];
}

ecs::Entity TilesPanel::tileButton(scene::TileId tile) const noexcept {
    const auto found = std::ranges::find(m_tiles, tile, &PaletteTile::tile);
    return found != m_tiles.end() ? found->button : ecs::Entity{};
}

ecs::Entity TilesPanel::terrainButton(usize index) const noexcept {
    return index < m_shownTerrains ? m_terrains[index] : ecs::Entity{};
}

ecs::Entity TilesPanel::sideButton(u8 bit) const noexcept {
    const auto found = std::ranges::find(m_sides, bit, &Side::bit);
    return found != m_sides.end() ? found->button : ecs::Entity{};
}

ecs::Entity TilesPanel::kindBrushButton(usize kind) const noexcept {
    return kind < m_kindBrushes.size() ? m_kindBrushes[kind] : ecs::Entity{};
}

void TilesPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    buildBar(context, root);
    const EditorMetrics& metrics = ui.metrics();
    const ecs::Entity body = ui.row(root, Vec2{0.0F}, styles::kPanel, 1.0F, metrics.padding);
    const ecs::Entity palette = ui.scrolling(body, styles::kPanel);
    m_terrainGrid = ui.box(palette, Vec2{0.0F}, styles::kPanel);
    window.add<scene::UiContainer>(m_terrainGrid, scene::UiContainer{.kind = scene::UiLayoutKind::Grid,
                                                                     .spacing = 4.0F,
                                                                     .cross = scene::UiAlign::Start,
                                                                     .columns = 4,
                                                                     .fitHeight = true});
    m_tileGrid = ui.box(palette, Vec2{0.0F}, styles::kPanel);
    window.add<scene::UiContainer>(m_tileGrid, scene::UiContainer{.kind = scene::UiLayoutKind::Grid,
                                                                  .spacing = 2.0F,
                                                                  .cross = scene::UiAlign::Start,
                                                                  .columns = 8,
                                                                  .fitHeight = true});
    const ecs::Entity side = ui.scrolling(body, styles::kPanel, 0.0F);
    world.get<scene::UiRect>(side).size.x = 300.0F;
    buildSide(context, side);
    if (!world.hasResource<ActiveViewportTool>()) {
        world.insertResource<ActiveViewportTool>(ActiveViewportTool{});
    }
    world.resource<ActiveViewportTool>().tool = &m_tool;
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
    m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
}

void TilesPanel::buildBar(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = metrics.padding;
    scene::Scene& window = ui.scene();
    const ecs::Entity bar = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kPanel, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    for (usize index = 0; index < kKinds.size(); ++index) {
        m_kinds[index] = ui.button(bar, std::string(kKindLabels[index]), styles::kToolButton, {84.0F, 0.0F});
        window.add<scene::UiToggle>(m_kinds[index]);
    }
    ui.space(bar, {8.0F, 0.0F});
    m_layerButton = ui.button(bar, "No layer", styles::kButton, {140.0F, 0.0F});
    ui.tooltip(m_layerButton, "The layer painted: a click goes to the next");
    m_addLayer = ui.button(bar, "Add layer", styles::kButton, {90.0F, 0.0F});
    m_newMap = ui.button(bar, "New tilemap", styles::kButton, {104.0F, 0.0F});
    m_status = ui.text(bar, std::string(), styles::kTextMuted, {0.0F, 0.0F});
    window.add<scene::UiLayoutItem>(m_status, scene::UiLayoutItem{.grow = 1.0F});
}

void TilesPanel::buildSide(EditorContext& context, ecs::Entity column) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    scene::Scene& window = ui.scene();
    const auto row = [&](ecs::Entity parent, std::string_view label) {
        const ecs::Entity line =
            ui.row(parent, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, metrics.padding);
        ui.text(line, std::string(label), styles::kTextMuted, {96.0F, 0.0F});
        return line;
    };
    m_sideTitle = ui.text(column, "Pick a tile to set what it is.", styles::kText, {0.0F, metrics.rowHeight});
    m_tileRows = ui.column(column, Vec2{0.0F}, styles::kPanel);
    m_solid = ui.check(row(m_tileRows, "Solid"), false);
    m_shape = ui.button(row(m_tileRows, "Shape"), "full", styles::kButton, {120.0F, 0.0F});
    ui.tooltip(m_shape, "The part that collides: a click goes to the next shape");
    m_oneWay = ui.check(row(m_tileRows, "One way"), false);
    const ecs::Entity cells = row(m_tileRows, "Cell size");
    m_cellWidth = ui.numberField(cells, 16.0F, 0, 1.0F);
    m_cellHeight = ui.numberField(cells, 16.0F, 0, 1.0F);
    m_sidesTitle = ui.text(m_tileRows, std::string(), styles::kTextMuted, {0.0F, metrics.rowHeight});
    m_sidesGrid = ui.box(m_tileRows, {3.0F * 28.0F, 3.0F * 28.0F}, styles::kPanel);
    window.add<scene::UiContainer>(m_sidesGrid, scene::UiContainer{.kind = scene::UiLayoutKind::Grid,
                                                                   .spacing = 2.0F,
                                                                   .cross = scene::UiAlign::Start,
                                                                   .columns = 3});
    for (const u8 bit : kSideBits) {
        const ecs::Entity button =
            ui.button(m_sidesGrid, bit == 0 ? "In" : std::string(), styles::kToolButton, Vec2{26.0F});
        window.add<scene::UiToggle>(button);
        m_sides.push_back({.button = button, .bit = bit});
    }

    ui.text(column, "Generate", styles::kText, {0.0F, metrics.rowHeight});
    const ecs::Entity kinds = row(column, "Make");
    m_land = ui.button(kinds, "Land", styles::kToolButton, {70.0F, 0.0F});
    m_rooms = ui.button(kinds, "Rooms", styles::kToolButton, {70.0F, 0.0F});
    window.add<scene::UiToggle>(m_land, scene::UiToggle{.on = true});
    window.add<scene::UiToggle>(m_rooms);
    m_seed = ui.numberField(row(column, "Seed"), 1.0F, 0, 1.0F);
    const ecs::Entity from = row(column, "From cell");
    m_areaFields[0] = ui.numberField(from, 0.0F, 0, 1.0F);
    m_areaFields[1] = ui.numberField(from, 0.0F, 0, 1.0F);
    const ecs::Entity size = row(column, "Size");
    m_areaFields[2] = ui.numberField(size, 32.0F, 0, 1.0F);
    m_areaFields[3] = ui.numberField(size, 32.0F, 0, 1.0F);
    m_kindCount = ui.numberField(row(column, "Kinds"), 3.0F, 0, 1.0F);
    for (usize kind = 0; kind < m_kindRows.size(); ++kind) {
        m_kindRows[kind] = ui.row(column, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, metrics.padding);
        m_kindNames[kind] = ui.text(m_kindRows[kind], std::string(), styles::kTextMuted, {96.0F, 0.0F});
        m_kindBrushes[kind] = ui.button(m_kindRows[kind], std::string(), styles::kButton, {160.0F, 0.0F});
        ui.tooltip(m_kindBrushes[kind], "A click paints this kind with the brush's tile or terrain");
    }
    m_generate = ui.button(column, "Generate", styles::kButtonPrimary, {120.0F, metrics.rowHeight});
    ui.tooltip(m_generate, "Paints the area on the layer, as one step to undo");
    ecs::World& world = window.world();
    for (const ecs::Entity field : {m_seed, m_areaFields[0], m_areaFields[1], m_areaFields[2],
                                    m_areaFields[3], m_kindCount, m_cellWidth, m_cellHeight}) {
        world.get<scene::UiNumberField>(field).step = 1.0;
    }
    world.get<scene::UiNumberField>(m_seed).min = 0.0;
    world.get<scene::UiNumberField>(m_areaFields[2]).min = 1.0;
    world.get<scene::UiNumberField>(m_areaFields[3]).min = 1.0;
    world.get<scene::UiNumberField>(m_areaFields[2]).max = 1024.0;
    world.get<scene::UiNumberField>(m_areaFields[3]).max = 1024.0;
    world.get<scene::UiNumberField>(m_kindCount).min = 2.0;
    world.get<scene::UiNumberField>(m_kindCount).max = 4.0;
    world.get<scene::UiNumberField>(m_cellWidth).min = 1.0;
    world.get<scene::UiNumberField>(m_cellHeight).min = 1.0;
}

void TilesPanel::connect(EditorContext& context) {
    if (m_connected || context.app == nullptr) {
        return;
    }
    m_connected = true;
    m_mounts = &context.app->mounts();
}

void TilesPanel::followSelection(EditorContext& context) {
    Document& document = context.document;
    for (const ecs::Entity entity : document.selectedEntities()) {
        if (document.world().has<scene::Tilemap>(entity)) {
            m_tool.setMap(document.idOf(entity));
            return;
        }
    }
    // Nothing selected that is a map: the brush keeps the map it had, while it still is one.
    if (!m_tool.mapEntity(document)) {
        m_tool.setMap(0);
    }
}

void TilesPanel::readTilesetFile(EditorContext& context) {
    Document& document = context.document;
    const std::optional<ecs::Entity> map = m_tool.mapEntity(document);
    const auto* renderer = map ? document.world().tryGet<scene::TilemapRenderer>(*map) : nullptr;
    assets::AssetRegistry* registry = document.options().assets;
    std::string path;
    if (renderer != nullptr && !renderer->tileset.isNull() && registry != nullptr) {
        path = std::string(registry->path(renderer->tileset.id()));
    }
    if (m_mounts == nullptr || !endsWith(path, ".ttileset")) {
        m_def.reset();
        m_defPath.clear();
        return;
    }
    const u32 version = renderer->tileset.version();
    if (path == m_defPath && m_def && version == m_defVersion) {
        return;
    }
    m_defPath = path;
    m_defVersion = version;
    m_def.reset();
    const Result<std::vector<std::byte>> bytes = m_mounts->readFile(path);
    if (!bytes) {
        TESERRA_LOG_WARN(LogCategory::App, "The tileset '{}' cannot be read: {}", path, bytes.error());
        return;
    }
    Result<scene::TilesetDef> def = scene::parseTilesetDef(
        std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size())); // NOLINT
    if (!def) {
        TESERRA_LOG_WARN(LogCategory::App, "The tileset '{}' cannot be edited: {}", path, def.error());
        return;
    }
    m_def = std::move(*def);
}

void TilesPanel::writeTilesetFile(EditorContext& context) {
    if (!m_def || m_mounts == nullptr) {
        return;
    }
    const std::string text = scene::writeTilesetDef(*m_def);
    Document& document = context.document;
    // Through the document's history when it edits files, so undo takes the change back; written directly
    // otherwise.
    if (document.options().files != nullptr) {
        if (const Result<void> changed = document.changeFile("Edit tileset", m_defPath, text); !changed) {
            TESERRA_LOG_WARN(LogCategory::App, "The tileset '{}' cannot be changed: {}", m_defPath,
                             changed.error());
        }
        return;
    }
    const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(text.data()),
                                           text.size()); // NOLINT
    if (const Result<void> written = m_mounts->writeFile(m_defPath, bytes); !written) {
        TESERRA_LOG_WARN(LogCategory::App, "The tileset '{}' cannot be written: {}", m_defPath,
                         written.error());
        return;
    }
    // The tilemap shows the change at once, without waiting for hot reload.
    const std::optional<ecs::Entity> map = m_tool.mapEntity(document);
    const auto* renderer = map ? document.world().tryGet<scene::TilemapRenderer>(*map) : nullptr;
    if (assets::AssetRegistry* registry = document.options().assets;
        registry != nullptr && renderer != nullptr) {
        if (const Result<void> reloaded = registry->reload(renderer->tileset.id()); !reloaded) {
            TESERRA_LOG_WARN(LogCategory::App, "The tileset '{}' did not load again: {}", m_defPath,
                             reloaded.error());
        }
    }
}

std::string TilesPanel::choiceName(const std::optional<TileChoice>& choice,
                                   const scene::Tileset* tileset) const {
    if (!choice) {
        return "Empty";
    }
    if (choice->terrain) {
        return tileset != nullptr && *choice->terrain < tileset->terrains().size()
                   ? std::string(tileset->terrainName(*choice->terrain))
                   : std::format("Terrain {}", *choice->terrain + 1);
    }
    return choice->tile == scene::kNoTile ? std::string("Empty") : std::format("Tile {}", choice->tile);
}

void TilesPanel::showPalette(EditorContext& context) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const scene::Tileset* tileset = m_tool.tileset(context.document);
    const std::optional<ecs::Entity> map = m_tool.mapEntity(context.document);
    const auto* renderer = map ? context.document.world().tryGet<scene::TilemapRenderer>(*map) : nullptr;
    const u64 version = renderer != nullptr ? renderer->tileset.version() : 0;
    if (tileset != m_shownTileset || version != m_shownVersion) {
        m_shownTileset = tileset;
        m_shownVersion = version;
        const usize tiles = tileset != nullptr ? std::min(tileset->tileCount(), kMaxTiles) : 0;
        while (m_tiles.size() < tiles) {
            PaletteTile tile;
            tile.button = ui.box(m_tileGrid, Vec2{kTileSize}, styles::kRow);
            window.add<scene::UiButton>(tile.button);
            window.add<scene::UiToggle>(tile.button);
            tile.picture = ui.rect(tile.button, scene::UiRect::filled(3.0F), styles::kView);
            m_tiles.push_back(tile);
        }
        for (usize index = 0; index < m_tiles.size(); ++index) {
            PaletteTile& tile = m_tiles[index];
            const bool shown = index < tiles;
            world.get<scene::UiRect>(tile.button).visible = shown;
            scene::SpriteRenderer& picture = world.get<scene::SpriteRenderer>(tile.picture);
            tile.tile = shown ? static_cast<scene::TileId>(index + 1) : scene::kNoTile;
            picture.texture = shown ? tileset->sheet().texture() : assets::Asset<renderer::Texture>{};
            if (shown) {
                picture.uv = tileset->uv(tile.tile);
            }
        }
        m_shownTerrains = tileset != nullptr ? tileset->terrains().size() : 0;
        while (m_terrains.size() < m_shownTerrains) {
            const ecs::Entity button = ui.button(m_terrainGrid, std::string(), styles::kToolButton,
                                                 {104.0F, ui.metrics().rowHeight});
            window.add<scene::UiToggle>(button);
            m_terrains.push_back(button);
        }
        for (usize index = 0; index < m_terrains.size(); ++index) {
            world.get<scene::UiRect>(m_terrains[index]).visible = index < m_shownTerrains;
            if (index < m_shownTerrains) {
                ui.setText(m_terrains[index], tileset->terrainName(index));
            }
        }
    }
    // As many columns as the palette's width holds.
    if (const scene::UiResolved* grid = world.tryGet<scene::UiResolved>(m_tileGrid)) {
        const auto columns =
            static_cast<u32>(std::max(1.0F, std::floor(grid->rect.size.x / (kTileSize + 2.0F))));
        world.get<scene::UiContainer>(m_tileGrid).columns = columns;
        world.get<scene::UiContainer>(m_terrainGrid).columns =
            static_cast<u32>(std::max(1.0F, std::floor(grid->rect.size.x / 108.0F)));
    }
    const TileChoice& choice = m_tool.choice();
    for (const PaletteTile& tile : m_tiles) {
        world.get<scene::UiToggle>(tile.button).on = !choice.terrain && tile.tile == choice.tile;
    }
    for (usize index = 0; index < m_terrains.size(); ++index) {
        world.get<scene::UiToggle>(m_terrains[index]).on = choice.terrain == index;
    }
}

void TilesPanel::showSide(EditorContext& context) {
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    const scene::Tileset* tileset = m_tool.tileset(context.document);
    const bool editable = m_def.has_value() && m_inspected != scene::kNoTile;
    if (!m_def) {
        ui.setText(m_sideTitle, tileset != nullptr ? "This tileset is not a .ttileset file to edit."
                                                   : "The tilemap's tileset shows here once it is set.");
    } else if (m_inspected == scene::kNoTile) {
        ui.setText(m_sideTitle, "Pick a tile to set what it is.");
    } else {
        ui.setText(m_sideTitle, std::format("Tile {}", m_inspected));
    }
    world.get<scene::UiRect>(m_tileRows).visible = editable;
    if (editable) {
        const scene::TileProperties& tile = m_def->properties(m_inspected);
        world.get<scene::UiToggle>(m_solid).on = tile.solid;
        world.get<scene::UiToggle>(m_oneWay).on = tile.oneWay;
        ui.setText(m_shape, scene::tileShapeName(tile.shape));
        for (const auto& [field, value] :
             {std::pair{m_cellWidth, m_def->cellSize.x}, std::pair{m_cellHeight, m_def->cellSize.y}}) {
            scene::UiNumberField& number = world.get<scene::UiNumberField>(field);
            if (!number.editing && !number.dragging) {
                number.value = static_cast<f64>(value);
            }
        }
        const std::optional<usize> terrain = m_tool.choice().terrain;
        const scene::TerrainDef* def =
            terrain && *terrain < m_def->terrains.size() ? &m_def->terrains[*terrain] : nullptr;
        world.get<scene::UiRect>(m_sidesGrid).visible = def != nullptr;
        ui.setText(m_sidesTitle, def != nullptr ? std::format("Sides that are {}", def->name)
                                                : std::string("Choose a terrain to mark its sides."));
        if (def != nullptr) {
            const std::optional<u8> mask = def->maskOf(m_inspected);
            const u8 used = sidesOf(def->kind);
            for (const Side& side : m_sides) {
                const bool middle = side.bit == 0;
                world.get<scene::UiButton>(side.button).disabled = !middle && (used & side.bit) == 0;
                world.get<scene::UiToggle>(side.button).on =
                    mask.has_value() && (middle || (*mask & side.bit) != 0);
            }
        }
    }

    // The generation's kinds and what paints them.
    const bool rooms = m_generation.generator == TileGenerator::Rooms;
    const usize kinds = rooms ? 2 : std::clamp<usize>(m_generation.kinds, 2, 4);
    world.get<scene::UiToggle>(m_land).on = !rooms;
    world.get<scene::UiToggle>(m_rooms).on = rooms;
    world.get<scene::UiRect>(m_kindCount).visible = !rooms;
    for (usize kind = 0; kind < m_kindRows.size(); ++kind) {
        world.get<scene::UiRect>(m_kindRows[kind]).visible = kind < kinds;
        if (kind < kinds) {
            ui.setText(m_kindNames[kind], rooms ? (kind == scene::kRoomRock ? "Rock" : "Floor")
                                                : std::format("Kind {}", kind + 1));
            ui.setText(m_kindBrushes[kind], choiceName(m_generation.brushFor(kind, tileset), tileset));
        }
    }
    world.get<scene::UiButton>(m_generate).disabled = !m_tool.mapEntity(context.document);
}

void TilesPanel::handleClicks(EditorContext& context) {
    Document& document = context.document;
    ecs::World& world = context.ui.scene().world();
    const std::optional<ecs::Entity> map = m_tool.mapEntity(document);
    bool tilesetChanged = false;
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        const ecs::Entity clicked = click.entity;
        for (usize index = 0; index < kKinds.size(); ++index) {
            if (clicked == m_kinds[index]) {
                m_tool.setKind(m_tool.kind() == kKinds[index] ? std::nullopt : std::optional(kKinds[index]));
                return;
            }
        }
        if (clicked == m_layerButton && map) {
            const usize layers = document.world().get<scene::Tilemap>(*map).layers.size();
            m_tool.setLayer(layers == 0 ? 0 : (m_tool.layer() + 1) % layers);
            return;
        }
        if (clicked == m_addLayer && map) {
            const usize layers = document.world().get<scene::Tilemap>(*map).layers.size();
            if (const Result<void> added = addTileLayer(document, *map, std::format("Layer {}", layers + 1));
                added) {
                m_tool.setLayer(layers);
            }
            return;
        }
        if (clicked == m_newMap) {
            if (const Result<ecs::Entity> made = newTilemap(document, "Tilemap"); made) {
                m_tool.setMap(document.idOf(*made));
                m_tool.setKind(TileToolKind::Paint);
            }
            return;
        }
        if (const auto tile = std::ranges::find(m_tiles, clicked, &PaletteTile::button);
            tile != m_tiles.end()) {
            m_tool.setChoice(TileChoice{.tile = tile->tile});
            m_inspected = tile->tile;
            if (!m_tool.kind() || m_tool.kind() == TileToolKind::Erase ||
                m_tool.kind() == TileToolKind::Pick) {
                m_tool.setKind(TileToolKind::Paint);
            }
            return;
        }
        if (const auto terrain = std::ranges::find(m_terrains, clicked); terrain != m_terrains.end()) {
            m_tool.setChoice(TileChoice{.tile = m_tool.choice().tile,
                                        .terrain = static_cast<usize>(terrain - m_terrains.begin())});
            if (!m_tool.kind() || m_tool.kind() == TileToolKind::Erase ||
                m_tool.kind() == TileToolKind::Pick) {
                m_tool.setKind(TileToolKind::Paint);
            }
            return;
        }
        if (clicked == m_shape && m_def && m_inspected != scene::kNoTile) {
            scene::TileProperties& tile = m_def->properties(m_inspected);
            const auto found = std::ranges::find(kShapes, tile.shape);
            tile.shape = kShapes[(static_cast<usize>(found - kShapes.begin()) + 1) % kShapes.size()];
            tilesetChanged = true;
            return;
        }
        if (const auto side = std::ranges::find(m_sides, clicked, &Side::button);
            side != m_sides.end() && m_def && m_inspected != scene::kNoTile && m_tool.choice().terrain &&
            *m_tool.choice().terrain < m_def->terrains.size()) {
            scene::TerrainDef& terrain = m_def->terrains[*m_tool.choice().terrain];
            const std::optional<u8> mask = terrain.maskOf(m_inspected);
            const u8 used = sidesOf(terrain.kind);
            if (side->bit == 0) {
                if (mask) {
                    terrain.remove(m_inspected);
                } else {
                    terrain.assign(m_inspected, used);
                }
            } else if ((used & side->bit) != 0) {
                terrain.assign(m_inspected, static_cast<u8>(mask.value_or(0) ^ side->bit));
            }
            tilesetChanged = true;
            return;
        }
        if (clicked == m_land || clicked == m_rooms) {
            const TileGenerator generator = clicked == m_land ? TileGenerator::Land : TileGenerator::Rooms;
            if (generator != m_generation.generator) {
                m_generation.generator = generator;
                m_generation.brushes.clear();
            }
            return;
        }
        if (const auto brush = std::ranges::find(m_kindBrushes, clicked); brush != m_kindBrushes.end()) {
            const auto kind = static_cast<usize>(brush - m_kindBrushes.begin());
            if (m_generation.brushes.size() <= kind) {
                m_generation.brushes.resize(kind + 1);
            }
            m_generation.brushes[kind] = m_tool.choice();
            return;
        }
        if (clicked == m_generate) {
            generate(context);
        }
    });
    world.resource<ecs::Events<scene::UiToggled>>().read(
        m_toggleCursor, [&](const scene::UiToggled& toggled) {
            if (!m_def || m_inspected == scene::kNoTile) {
                return;
            }
            if (toggled.entity == m_solid) {
                m_def->properties(m_inspected).solid = toggled.on;
                tilesetChanged = true;
            } else if (toggled.entity == m_oneWay) {
                m_def->properties(m_inspected).oneWay = toggled.on;
                tilesetChanged = true;
            }
        });
    world.resource<ecs::Events<scene::UiValueChanged>>().read(
        m_valueCursor, [&](const scene::UiValueChanged& changed) {
            const auto whole = [&](f32 low) { return std::max(low, std::round(changed.value)); };
            if (changed.entity == m_seed) {
                m_generation.seed = static_cast<u64>(whole(0.0F));
            } else if (changed.entity == m_kindCount) {
                m_generation.kinds = static_cast<usize>(std::clamp(whole(2.0F), 2.0F, 4.0F));
            } else if (changed.entity == m_areaFields[0] || changed.entity == m_areaFields[1]) {
                const IVec2 size = m_generation.area.max - m_generation.area.min;
                IVec2& from = m_generation.area.min;
                (changed.entity == m_areaFields[0] ? from.x : from.y) =
                    static_cast<i32>(std::round(changed.value));
                m_generation.area.max = from + size;
            } else if (changed.entity == m_areaFields[2]) {
                m_generation.area.max.x = m_generation.area.min.x + static_cast<i32>(whole(1.0F)) - 1;
            } else if (changed.entity == m_areaFields[3]) {
                m_generation.area.max.y = m_generation.area.min.y + static_cast<i32>(whole(1.0F)) - 1;
            } else if (m_def && (changed.entity == m_cellWidth || changed.entity == m_cellHeight)) {
                (changed.entity == m_cellWidth ? m_def->cellSize.x : m_def->cellSize.y) =
                    static_cast<u32>(whole(1.0F));
                tilesetChanged = true;
            }
        });
    if (tilesetChanged) {
        writeTilesetFile(context);
    }
}

void TilesPanel::generate(EditorContext& context) {
    Document& document = context.document;
    const std::optional<ecs::Entity> map = m_tool.mapEntity(document);
    if (!map) {
        return;
    }
    const scene::Tileset* tileset = m_tool.tileset(document);
    const scene::TileLayout layout = m_generation.layout();
    const bool rooms = m_generation.generator == TileGenerator::Rooms;
    const usize kinds = rooms ? 2 : std::clamp<usize>(m_generation.kinds, 2, 4);
    std::vector<scene::TileBrush> brushes(kinds);
    for (usize kind = 0; kind < kinds; ++kind) {
        const std::optional<TileChoice> choice = m_generation.brushFor(kind, tileset);
        brushes[kind] = choice ? TileTool::brushOf(*choice, tileset) : scene::TileBrush{};
    }
    const std::span<const scene::Terrain> terrains =
        tileset != nullptr ? tileset->terrains() : std::span<const scene::Terrain>{};
    const TileTarget target{.map = *map, .layer = m_tool.layer(), .terrains = terrains};
    if (const Result<void> painted = paintLayout(document, target, layout, brushes); !painted) {
        TESERRA_LOG_WARN(LogCategory::App, "The area cannot be generated: {}", painted.error());
    }
}

void TilesPanel::update(EditorContext& context) {
    connect(context);
    followSelection(context);
    readTilesetFile(context);
    handleClicks(context);
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    Document& document = context.document;
    const std::optional<ecs::Entity> map = m_tool.mapEntity(document);
    for (usize index = 0; index < kKinds.size(); ++index) {
        world.get<scene::UiToggle>(m_kinds[index]).on = m_tool.kind() == kKinds[index];
        world.get<scene::UiButton>(m_kinds[index]).disabled = !map;
    }
    world.get<scene::UiButton>(m_layerButton).disabled = !map;
    world.get<scene::UiButton>(m_addLayer).disabled = !map;
    if (map) {
        const scene::Tilemap& tilemap = document.world().get<scene::Tilemap>(*map);
        if (m_tool.layer() >= tilemap.layers.size()) {
            m_tool.setLayer(0);
        }
        ui.setText(m_layerButton, tilemap.layers.empty() ? std::string_view("No layer")
                                                         : tilemap.layers[m_tool.layer()].name());
        const scene::Tileset* tileset = m_tool.tileset(document);
        ui.setText(m_status, tileset == nullptr
                                 ? std::string("Give the Tilemap Renderer a tileset: drop a .ttileset on it.")
                                 : std::format("{} tiles, {} terrains", tileset->tileCount(),
                                               tileset->terrains().size()));
    } else {
        ui.setText(m_layerButton, "No layer");
        ui.setText(m_status, "Select a tilemap to paint it, or make one.");
    }
    showPalette(context);
    showSide(context);
}

} // namespace teserra::editor
