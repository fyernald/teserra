#pragma once

// The Tiles panel (docs/architecture/editor.md#tiles, #1033): the brush of the selected tilemap. Its bar
// picks what a press in the viewport does (paint, rectangle, fill, erase, pick) and the layer; the palette
// shows the tiles and terrains of the map's tileset to paint with; beside it, the selected tile's collision
// and the sides a terrain draws it for, written to the tileset's file (`.ttileset`), and an area made from
// rules and a seed, painted as one edit.

#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/tile_tool.hpp>
#include <teserra/scene/tile_generation.hpp>
#include <teserra/scene/tileset_file.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {
class AssetRegistry;
class MountTable;
} // namespace teserra::assets

namespace teserra::editor {

/// What a generation makes.
enum class TileGenerator : u8 {
    /// Land that flows from one kind of ground into the next (scene::noiseLayout()).
    Land,
    /// Rooms with corridors between them (scene::roomLayout()).
    Rooms,
};

/// The rules of a generation in the Tiles panel, and what it paints each kind of ground with.
struct TileGeneration {
    /// Land or rooms.
    TileGenerator generator = TileGenerator::Land;
    /// The seed: the same seed and rules make the same area.
    u64 seed = 1;
    /// The cells it fills.
    scene::TileRect area{.min = {0, 0}, .max = {31, 31}};
    /// How many kinds of ground land has (2 to 4), split evenly; rooms always have two, rock and floor.
    usize kinds = 3;
    /// What each kind is painted with, by kind; one not chosen is painted as brushFor() says.
    std::vector<std::optional<TileChoice>> brushes{};

    /// What kind `kind` is painted with: its brush, else the tileset's terrain of the same index, else its
    /// tile of the same number (kind 0 with tile 1), else nothing, which empties the cells.
    [[nodiscard]] std::optional<TileChoice> brushFor(usize kind, const scene::Tileset* tileset) const;

    /// The layout of the rules: land or rooms over `area` with `seed`.
    [[nodiscard]] scene::TileLayout layout() const;
};

/// The tilemap brush and its palette.
class TilesPanel final : public Panel {
public:
    /// Tiles shown in the palette at most.
    static constexpr usize kMaxTiles = 512;
    /// The size of a tile of the palette.
    static constexpr f32 kTileSize = 36.0F;

    /// The brush on the App's files: tileset files are read and written through App::mounts().
    TilesPanel() = default;
    /// The brush on `mounts` (null: tilesets are not edited), for tests and tools.
    explicit TilesPanel(assets::MountTable* mounts);
    ~TilesPanel() override;
    TilesPanel(const TilesPanel&) = delete;
    TilesPanel& operator=(const TilesPanel&) = delete;
    TilesPanel(TilesPanel&&) = delete;
    TilesPanel& operator=(TilesPanel&&) = delete;

    [[nodiscard]] std::string_view title() const noexcept override { return "Tiles"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The brush that the viewport hands the mouse to.
    [[nodiscard]] TileTool& tool() noexcept { return m_tool; }
    /// The rules of the next generation.
    [[nodiscard]] TileGeneration& generation() noexcept { return m_generation; }
    /// The tile whose collision and terrain sides show, or kNoTile.
    [[nodiscard]] scene::TileId inspectedTile() const noexcept { return m_inspected; }
    /// The file of the map's tileset, when it is one the panel edits: a `.ttileset` read through the mounts.
    [[nodiscard]] const scene::TilesetDef* tilesetFile() const noexcept { return m_def ? &*m_def : nullptr; }

    /// The button of `kind` in the bar.
    [[nodiscard]] ecs::Entity kindButton(TileToolKind kind) const noexcept;
    /// The button that shows the layer painted and goes to the next one.
    [[nodiscard]] ecs::Entity layerButton() const noexcept { return m_layerButton; }
    /// The button that adds a layer.
    [[nodiscard]] ecs::Entity addLayerButton() const noexcept { return m_addLayer; }
    /// The button that makes a tilemap.
    [[nodiscard]] ecs::Entity newMapButton() const noexcept { return m_newMap; }
    /// The words of the bar: what to do first, or which map is painted.
    [[nodiscard]] ecs::Entity statusText() const noexcept { return m_status; }
    /// The palette's button of tile `tile` (1 or more), if it shows.
    [[nodiscard]] ecs::Entity tileButton(scene::TileId tile) const noexcept;
    /// The palette's button of terrain `index`, if it shows.
    [[nodiscard]] ecs::Entity terrainButton(usize index) const noexcept;
    /// The check that makes the inspected tile solid.
    [[nodiscard]] ecs::Entity solidCheck() const noexcept { return m_solid; }
    /// The button that shows the inspected tile's shape and goes to the next.
    [[nodiscard]] ecs::Entity shapeButton() const noexcept { return m_shape; }
    /// The check that makes the inspected tile one way.
    [[nodiscard]] ecs::Entity oneWayCheck() const noexcept { return m_oneWay; }
    /// The button of neighbor `bit` (a `scene::neighbor::` bit) of the terrain sides, or of the middle (0),
    /// which takes the tile in or out of the chosen terrain.
    [[nodiscard]] ecs::Entity sideButton(u8 bit) const noexcept;
    /// The button that paints the generation.
    [[nodiscard]] ecs::Entity generateButton() const noexcept { return m_generate; }
    /// The button that gives kind `kind` of the generation the brush's choice.
    [[nodiscard]] ecs::Entity kindBrushButton(usize kind) const noexcept;

private:
    struct PaletteTile {
        ecs::Entity button{};
        ecs::Entity picture{};
        scene::TileId tile = scene::kNoTile;
    };
    struct Side {
        ecs::Entity button{};
        u8 bit = 0;
    };

    void connect(EditorContext& context);
    void buildBar(EditorContext& context, ecs::Entity root);
    void buildSide(EditorContext& context, ecs::Entity column);
    // Follows the selection: the first selected tilemap is the one painted.
    void followSelection(EditorContext& context);
    // Reads the map's tileset file again when the map or its tileset changed.
    void readTilesetFile(EditorContext& context);
    void showPalette(EditorContext& context);
    void showSide(EditorContext& context);
    void handleClicks(EditorContext& context);
    // Writes the tileset file after `edit` changed it.
    void writeTilesetFile(EditorContext& context);
    void generate(EditorContext& context);
    [[nodiscard]] std::string choiceName(const std::optional<TileChoice>& choice,
                                         const scene::Tileset* tileset) const;

    assets::MountTable* m_mounts = nullptr;
    bool m_connected = false;
    TileTool m_tool;
    TileGeneration m_generation{.brushes = {}};
    scene::TileId m_inspected = scene::kNoTile;
    std::optional<scene::TilesetDef> m_def;
    std::string m_defPath;                // the virtual path of the tileset file read into m_def
    u32 m_defVersion = 0;                 // the version of the tileset's asset it was read at
    const void* m_shownTileset = nullptr; // the tileset the palette was made for
    u64 m_shownVersion = ~u64{0};
    usize m_shownTerrains = 0;
    std::array<ecs::Entity, 5> m_kinds{};
    ecs::Entity m_layerButton{};
    ecs::Entity m_addLayer{};
    ecs::Entity m_newMap{};
    ecs::Entity m_status{};
    ecs::Entity m_terrainGrid{};
    ecs::Entity m_tileGrid{};
    std::vector<PaletteTile> m_tiles;
    std::vector<ecs::Entity> m_terrains;
    ecs::Entity m_sideTitle{};
    ecs::Entity m_tileRows{};
    ecs::Entity m_solid{};
    ecs::Entity m_shape{};
    ecs::Entity m_oneWay{};
    ecs::Entity m_sidesTitle{};
    ecs::Entity m_sidesGrid{};
    std::vector<Side> m_sides;
    ecs::Entity m_cellWidth{};
    ecs::Entity m_cellHeight{};
    ecs::Entity m_land{};
    ecs::Entity m_rooms{};
    ecs::Entity m_seed{};
    std::array<ecs::Entity, 4> m_areaFields{};
    ecs::Entity m_kindCount{};
    std::array<ecs::Entity, 4> m_kindRows{};
    std::array<ecs::Entity, 4> m_kindNames{};
    std::array<ecs::Entity, 4> m_kindBrushes{};
    ecs::Entity m_generate{};
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_toggleCursor;
    ecs::EventCursor m_valueCursor;
};

} // namespace teserra::editor
