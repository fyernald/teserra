#pragma once

// The tilemap brush of the viewport (docs/architecture/editor.md#tiles, #1033): paints, draws rectangles,
// fills, erases and picks tiles on a layer of a map, with a tile of its tileset or one of the tileset's
// terrains, through the tile edits (tile_edits.hpp), so every stroke is one step of the history. The Tiles
// panel chooses what it does; the viewport hands it the mouse (ViewportTool).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/editor/viewport_tool.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tile_regions.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>

#include <optional>

namespace teserra::editor {

/// What a press and a drag of the brush do.
enum class TileToolKind : u8 {
    /// Paints the cells the mouse goes over.
    Paint,
    /// Paints the rectangle from where the mouse was pressed to where it is let go.
    Rectangle,
    /// Paints the connected area of the same tiles round the cell clicked, up to the edge of the view.
    Fill,
    /// Empties the cells the mouse goes over.
    Erase,
    /// Takes the tile clicked, or its terrain, as what the brush paints, and goes back to painting.
    Pick,
};

/// What the brush paints: a tile of the tileset, or one of its terrains.
struct TileChoice {
    /// The tile, when `terrain` is empty; kNoTile paints nothing but erases.
    scene::TileId tile = 1;
    /// The index of the terrain in the tileset (Tileset::terrains()), which picks each tile.
    std::optional<usize> terrain{};

    /// Whether the two paint the same.
    friend bool operator==(const TileChoice&, const TileChoice&) = default;
};

/// The map's cell under the world point `world`, placed by the map's world matrix `toWorld`.
[[nodiscard]] IVec2 tileCellAt(const scene::Tilemap& map, const Mat4& toWorld, Vec2 world) noexcept;
/// The cells that the world box `visible` reaches, for a fill: those under its corners and between them.
[[nodiscard]] scene::TileRect tileCellsIn(const scene::Tilemap& map, const Mat4& toWorld,
                                          const Aabb& visible) noexcept;
/// Where the entity `map` is in the world: its GlobalTransform, else its Transform, else none.
[[nodiscard]] Mat4 tilemapToWorld(ecs::World& world, ecs::Entity map) noexcept;

/// The tilemap brush: what it paints with, how, and on which layer of which map.
class TileTool final : public ViewportTool {
public:
    /// The map it paints, by its document id (Document::idOf()); 0 for none.
    [[nodiscard]] u64 map() const noexcept { return m_map; }
    /// Paints the map of document id `id` from now on, from its first layer.
    void setMap(u64 id) noexcept;
    /// The index of the layer it paints, from the bottom.
    [[nodiscard]] usize layer() const noexcept { return m_layer; }
    /// Paints layer `layer` of the map from now on.
    void setLayer(usize layer) noexcept { m_layer = layer; }
    /// What a press does, or nothing: then the viewport selects as usual.
    [[nodiscard]] std::optional<TileToolKind> kind() const noexcept { return m_kind; }
    /// Makes a press do `kind`, or leaves the mouse to the viewport.
    void setKind(std::optional<TileToolKind> kind) noexcept { m_kind = kind; }
    /// What it paints.
    [[nodiscard]] const TileChoice& choice() const noexcept { return m_choice; }
    /// Paints `choice` from now on.
    void setChoice(const TileChoice& choice) noexcept { m_choice = choice; }

    /// The entity of the map it paints, alive with a Tilemap; none otherwise.
    [[nodiscard]] std::optional<ecs::Entity> mapEntity(Document& document) const;
    /// The tileset of the map it paints, once it is loaded; nullptr otherwise.
    [[nodiscard]] const scene::Tileset* tileset(Document& document) const;
    /// The brush of the tile edits for `choice` on `tileset` (a terrain the set does not have paints
    /// nothing).
    [[nodiscard]] static scene::TileBrush brushOf(const TileChoice& choice,
                                                  const scene::Tileset* tileset) noexcept;
    /// The cell under the mouse, the last frame it was over the view; none otherwise.
    [[nodiscard]] std::optional<IVec2> hoveredCell() const noexcept { return m_hovered; }

    /// Whether a kind is chosen and the map has the layer.
    [[nodiscard]] bool takesPointer(Document& document) const override;
    /// Paints, draws a rectangle, fills, erases or picks with the mouse.
    void pointer(Document& document, const ViewPointer& pointer) override;
    /// The cell under the mouse, or the rectangle being drawn.
    void draw(Document& document, renderer::DebugDrawList& lines, const ViewPointer& pointer) const override;

private:
    u64 m_map = 0;
    usize m_layer = 0;
    std::optional<TileToolKind> m_kind{};
    TileChoice m_choice{};
    std::optional<IVec2> m_hovered{};
    std::optional<IVec2> m_last{};  // where the stroke was the frame before, while one lasts
    std::optional<IVec2> m_start{}; // where a rectangle began, while it is drawn
    u64 m_strokes = 0;              // the strokes made, for their gesture keys
};

} // namespace teserra::editor
