#pragma once

// Tileset files (`.ttileset`, docs/adr/0052-tileset-files.md, #1033): a texture cut into a grid, what each
// tile is to gameplay (solid, its shape, one way, its animation) and the terrains its tiles paint. A
// tilemap's TilemapRenderer names one by path; the editor's tileset editor writes them.
//
//   {
//     "version": 1,
//     "texture": "terrain.png",
//     "grid": {"cellSize": [16, 16]},
//     "tiles": [{"id": 5, "solid": true, "shape": "slope"}],
//     "terrains": [{"name": "Grass", "kind": "edges", "tiles": [1, 2, 3, ...16 ids, 0 for none]}]
//   }
//
//   Asset<Tileset> tiles = app.assets().load<Tileset>("assets://tiles/terrain.ttileset");

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tileset.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// The version of the tileset files written; files of another version are not read.
inline constexpr i64 kTilesetFileVersion = 1;

/// A terrain as a tileset file lists it.
struct TerrainDef {
    /// What tools call it, such as "Grass".
    std::string name{};
    /// What its tiles are chosen by.
    TerrainKind kind = TerrainKind::Edges;
    /// Its table: terrainTileCount(kind) tiles in the order of terrainSlot(), kNoTile where none is drawn.
    std::vector<TileId> tiles{};

    /// A terrain of `kind` called `name` with no tiles yet.
    [[nodiscard]] static TerrainDef empty(std::string name, TerrainKind kind);
    /// The neighbors (or corners) that `tile` is drawn for (terrainSlotMask()), if it is one of the tiles.
    [[nodiscard]] std::optional<u8> maskOf(TileId tile) const noexcept;
    /// Makes `tile` the tile drawn for the neighbors (or corners) `neighbors`, and for no other: what a tool
    /// that marks which sides of a tile are the terrain does.
    void assign(TileId tile, u8 neighbors);
    /// Takes `tile` out of the terrain.
    void remove(TileId tile) noexcept;
    /// Whether the two list the same tiles under the same name.
    friend bool operator==(const TerrainDef&, const TerrainDef&) = default;
};

/// What a tileset file says.
struct TilesetDef {
    /// The texture's path, relative to the file (or a virtual path such as "assets://tiles/terrain.png").
    std::string texture{};
    /// Width and height of a tile in texels; not zero.
    UVec2 cellSize{16U};
    /// Texels before the first cell, from the left and top edges.
    UVec2 margin{0U};
    /// Texels between neighboring cells.
    UVec2 spacing{0U};
    /// Texels per world unit.
    f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit;
    /// The properties of tile id n at index n - 1; tiles past the end have the defaults.
    std::vector<TileProperties> tiles{};
    /// The terrains, in the order tools list them.
    std::vector<TerrainDef> terrains{};

    /// The properties of `tile` (1 or more), the defaults for one without.
    [[nodiscard]] const TileProperties& properties(TileId tile) const noexcept;
    /// The properties of `tile` (1 or more) to change, making room for them.
    [[nodiscard]] TileProperties& properties(TileId tile);
    /// Whether the two say the same.
    friend bool operator==(const TilesetDef&, const TilesetDef&) = default;
};

/// The name a tileset file writes for `kind` ("edges", "blob", "corners"). Shapes are written by
/// tileShapeName() ("full", "slope", "half-bottom" and the others), as Tiled properties are.
[[nodiscard]] std::string_view terrainKindName(TerrainKind kind) noexcept;

/// Reads a tileset file. Errors (InvalidData) name what is wrong: not JSON, another version, no texture, a
/// missing or zero cell size, a tile id below 1 or listed twice, an unknown shape or terrain kind, a terrain
/// without a name or with the wrong number of tiles.
[[nodiscard]] Result<TilesetDef> parseTilesetDef(std::string_view json);
/// The text of `def` as a tileset file: tiles with only default properties are left out, so a file lists
/// what was set.
[[nodiscard]] std::string writeTilesetDef(const TilesetDef& def);
/// The tileset `def` describes, cut from `texture` (which must be loaded), with its terrains. Errors:
/// InvalidData when the grid does not fit the texture, or properties name more tiles than it has.
[[nodiscard]] Result<Tileset> buildTileset(const TilesetDef& def, assets::Asset<renderer::Texture> texture);

/// Loads tileset files (`.ttileset`) as Tileset assets, with their texture. Registered by
/// registerSceneAssetLoaders().
class TilesetLoader final : public assets::AssetLoader<Tileset> {
public:
    /// The name of the asset type, "Tileset".
    [[nodiscard]] std::string_view typeName() const override { return "Tileset"; }
    /// {"ttileset"}.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    /// Names the texture as a dependency, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    [[nodiscard]] Result<Tileset> load(assets::AssetLoadContext& context,
                                       std::span<const std::byte> bytes) override;
    /// Hot reload: the changed file replaces the tileset in place; a file that does not read leaves it.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Tileset& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"ttileset"};
};

} // namespace teserra::scene
