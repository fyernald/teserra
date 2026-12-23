#pragma once

// Tiled maps (docs/architecture/assets.md#tiled-maps): maps saved by the Tiled editor in its JSON format
// (.tmj), orthogonal, isometric, staggered or hexagonal, with embedded or external (.tsj) tilesets, tile,
// object, image and group layers, objects (rectangles, ellipses, points, polygons, polylines, tiles and text)
// and custom properties. This is the map as Tiled describes it, in pixels with y down; the scene layer turns
// it into a Tilemap and a Tileset
// (<teserra/scene/tiled.hpp>).
//
//   registry.registerLoader<TiledMap>(std::make_unique<TiledMapLoader>());
//   Asset<TiledMap> level = registry.load<TiledMap>("assets://maps/level1.tmj");
//
// Infinite maps load too: each tile layer's chunks become one grid around them (TiledTileLayer::start).
//
// Text objects keep their text and its style (TiledText), and objects placed from JSON templates (.tj) have
// the template's fields under their own.
//
// Unsupported features fail the load with an Error that names them: zstd layer data, the 120-degree turn of
// hexagonal tiles and XML templates (.tx).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace teserra::assets {

/// A custom property. Tiled's types map to: bool; int and object (an object id) to i64; float to f64;
/// string, color ("#AARRGGBB") and file (a virtual path, resolved like images) to std::string.
struct TiledProperty {
    /// The name of the property.
    std::string name{};
    /// The value, by the property's type.
    std::variant<bool, i64, f64, std::string> value{};

    /// Whether the name and the value are equal.
    friend bool operator==(const TiledProperty&, const TiledProperty&) = default;
};

/// The custom properties of a map, layer, object, tileset or tile, in the file's order.
struct TiledProperties {
    /// The properties, in the file's order.
    std::vector<TiledProperty> items{};

    /// The property named `name`, or nullptr.
    [[nodiscard]] const TiledProperty* find(std::string_view name) const noexcept;
    /// The value of a bool property named `name`; std::nullopt if there is none or it is not a bool.
    [[nodiscard]] std::optional<bool> getBool(std::string_view name) const noexcept;
    /// The value of an int property named `name`; std::nullopt if there is none or it is not an int.
    [[nodiscard]] std::optional<i64> getInt(std::string_view name) const noexcept;
    /// Floats, and ints converted.
    [[nodiscard]] std::optional<f64> getNumber(std::string_view name) const noexcept;
    /// The value of a string, color or file property named `name`; std::nullopt if there is none or it is
    /// another type.
    [[nodiscard]] std::optional<std::string_view> getString(std::string_view name) const noexcept;
};

/// What an object of an object layer is: the shape Tiled draws it as.
enum class TiledObjectShape : u8 {
    Rectangle, ///< `size` from the top-left corner at `position`.
    Ellipse,   ///< The ellipse inside the rectangle of a Rectangle.
    Point,     ///< `position` alone; `size` is 0.
    Polygon,   ///< A closed shape through `points`, at least 3.
    Polyline,  ///< An open line through `points`, at least 2.
    Tile,      ///< The tile `gid`, drawn `size` large with its bottom-left corner at `position`.
    Text,      ///< `text`, laid out in the rectangle of a Rectangle.
};

/// How the lines of a text object line up across its rectangle.
enum class TiledTextAlign : u8 {
    Left,
    Center,
    Right,
    Justify
};

/// Where the lines of a text object sit in its rectangle, from top to bottom.
enum class TiledTextVerticalAlign : u8 {
    Top,
    Center,
    Bottom
};

/// The text of a text object (#588), as Tiled lays it out in the object's rectangle.
struct TiledText {
    /// The text, with '\n' between lines.
    std::string text{};
    /// The font's family name in Tiled: a hint for choosing a font, not a file.
    std::string fontFamily{"sans-serif"};
    /// The font's size in pixels.
    u32 pixelSize = 16;
    /// Whether lines longer than the rectangle is wide wrap.
    bool wrap = false;
    /// The text's color, from Tiled's sRGB "#AARRGGBB", as a linear Color.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// Whether the text is bold.
    bool bold = false;
    /// Whether the text is italic.
    bool italic = false;
    /// Whether the text is underlined.
    bool underline = false;
    /// Whether the text is struck through.
    bool strikeout = false;
    /// Whether the font's kerning is used.
    bool kerning = true;
    /// How the lines line up across the rectangle.
    TiledTextAlign align = TiledTextAlign::Left;
    /// Where the lines sit in the rectangle, from top to bottom.
    TiledTextVerticalAlign verticalAlign = TiledTextVerticalAlign::Top;
};

/// An object of an object layer, in pixels with y down from the map's top-left corner.
struct TiledObject {
    /// The object's id in the map, unique across the map's layers.
    u32 id = 0;
    /// The object's name.
    std::string name{};
    /// The object's class (Tiled 1.9+) or type.
    std::string type{};
    /// What Tiled draws it as, which says which of `size`, `points`, `gid` and `text` it uses.
    TiledObjectShape shape = TiledObjectShape::Rectangle;
    /// The rectangle's top-left corner; the first point of a polygon or polyline is often here. For a tile,
    /// the bottom-left corner, as Tiled places tile objects.
    Vec2 position{0.0F};
    /// The size in pixels; 0 for a point.
    Vec2 size{0.0F};
    /// The points of a polygon or polyline, relative to `position`; empty for the other shapes.
    std::vector<Vec2> points{};
    /// The tile of a tile object, with Tiled's flip flags in its top bits (kTiledGidFlipX...); 0 for the
    /// other shapes.
    u32 gid = 0;
    /// The text of a text object; empty for the other shapes.
    TiledText text{};
    /// Degrees, clockwise, around `position`.
    f32 rotation = 0.0F;
    /// Whether Tiled shows the object.
    bool visible = true;
    /// The object's own properties, after those of its template that it does not set itself.
    TiledProperties properties{};
    /// The virtual path of the template (.tj) the object was placed from; empty for an object of its own.
    /// The object has the template's fields, apart from those the map sets for it.
    std::string templatePath{};
};

/// A frame of an animated tile (#757): another tile of the same tileset and how long it shows.
struct TiledFrame {
    /// The tile's index in its tileset, from 0.
    u32 tileId = 0;
    /// Seconds the frame shows (Tiled saves milliseconds).
    f32 seconds = 0.0F;
};

/// A tile of a tileset with custom properties, an animation or collision shapes (Tiled lists only those).
struct TiledTile {
    /// The tile's index in its tileset, from 0.
    u32 id = 0;
    /// The tile's custom properties.
    TiledProperties properties{};
    /// The frames of an animated tile, in order; empty for a tile that does not move.
    std::vector<TiledFrame> animation{};
    /// The shapes Tiled's collision editor gives the tile (#588): rectangles, ellipses, points, polygons and
    /// polylines, in pixels from the tile's top-left corner; empty for a tile without them.
    std::vector<TiledObject> collision{};
};

/// A tile of a Wang set: which of its eight positions are the set's colors. `wangId` goes round the tile from
/// the top: top, top right, right, bottom right, bottom, bottom left, left, top left; 0 is no color, n the
/// n-th color.
struct TiledWangTile {
    /// The tile's index in its tileset, from 0.
    u32 tileId = 0;
    /// The color at each of the eight positions (see above); 0 for none.
    std::array<u8, 8> wangId{};
};

/// A Wang set of a tileset: Tiled's autotiling rule (docs/architecture/renderer.md#terrains). `type` is
/// "edge", "corner" or "mixed".
struct TiledWangSet {
    /// The set's name in Tiled.
    std::string name{};
    /// "edge", "corner" or "mixed".
    std::string type{};
    /// How many colors the set has (the numbers a `wangId` may hold are 0 to this).
    u32 colorCount = 0;
    /// The tiles that have a `wangid` in this set.
    std::vector<TiledWangTile> tiles{};
};

/// The gids of a layer carry Tiled's flags in their top bits: mirrored left to right, mirrored top to bottom,
/// and turned over the diagonal (a quarter turn is the diagonal and one mirror). Bit 28, a hexagonal map's
/// rotation, is not supported.
inline constexpr u32 kTiledGidFlipX = 0x80000000U;
/// A gid's flag: mirrored top to bottom.
inline constexpr u32 kTiledGidFlipY = 0x40000000U;
/// A gid's flag: turned over the diagonal from the top-left corner to the bottom-right one.
inline constexpr u32 kTiledGidFlipDiagonal = 0x20000000U;
/// The bits of a gid that are flags.
inline constexpr u32 kTiledGidFlagMask = kTiledGidFlipX | kTiledGidFlipY | kTiledGidFlipDiagonal;
/// The bits of a gid that name the tile.
inline constexpr u32 kTiledGidIndexMask = ~kTiledGidFlagMask & ~0x10000000U;

/// A tileset cut from one image in a grid.
struct TiledTileset {
    /// The global tile id (gid) of the tileset's first tile; layer data uses gids.
    u32 firstGid = 1;
    /// The tileset's name.
    std::string name{};
    /// The virtual path of the external .tsj file the tileset was read from; empty for one embedded in the
    /// map.
    std::string source{};
    /// The image's virtual path, resolved against the file that names it (resolveRelativePath()):
    /// "assets://tiles/terrain.png".
    std::string image{};
    /// The size of the image in pixels.
    UVec2 imageSize{0U};
    /// The size of one tile in pixels.
    UVec2 tileSize{0U};
    /// Pixels by which every tile of the tileset is drawn away from its place, y down ("tileoffset").
    IVec2 tileOffset{0};
    /// Pixels around the grid and between its tiles.
    u32 margin = 0;
    /// Pixels between two tiles.
    u32 spacing = 0;
    /// How many tiles one row of the image holds.
    u32 columns = 0;
    /// How many tiles the tileset has.
    u32 tileCount = 0;
    /// The tiles with properties, by id.
    std::vector<TiledTile> tiles{};
    /// The tileset's custom properties.
    TiledProperties properties{};
    /// The Wang sets of the tileset.
    std::vector<TiledWangSet> wangSets{};

    /// Whether `gid` is one of this tileset's tiles; the flip flags in its top bits are not part of it.
    [[nodiscard]] bool contains(u32 gid) const noexcept {
        gid &= kTiledGidIndexMask;
        return gid >= firstGid && gid - firstGid < tileCount;
    }
    /// The properties of tile `id` (from 0); nullptr if it has none.
    [[nodiscard]] const TiledProperties* tileProperties(u32 id) const noexcept;
};

/// Every kind of layer has a name, a visibility, an opacity, an offset, a parallax factor and a tint. Group
/// layers are not kept as layers: a layer in a group has its group's name, a '/' and its own name
/// ("background/hills"), is visible if it and its groups are, has their offsets added to its own and their
/// opacities, parallax factors and tints multiplied with its own, as Tiled draws it. A group's own properties
/// are not kept.
///
/// A layer of tiles: width x height gids, row by row from the top row (Tiled's order), 0 for no tile. In an
/// infinite map the layer is the smallest grid around its chunks, with no tile where no chunk is; a layer
/// without chunks has size 0.
struct TiledTileLayer {
    /// The layer's name, after its groups' (see above).
    std::string name{};
    /// Tiled's tile coordinate (column, row down from the top) of the first gid: (0, 0) in a finite map, and
    /// the top-left corner of the chunks in an infinite one, which may be negative.
    IVec2 start{0};
    /// The width and height of the layer in tiles.
    UVec2 size{0U};
    /// The tile ids, `size.x * size.y` of them, row by row from the top; the flip flags are in their top
    /// bits.
    std::vector<u32> gids{};
    /// Whether Tiled shows the layer.
    bool visible = true;
    /// How opaque the layer is drawn, from 0 to 1.
    f32 opacity = 1.0F;
    /// The layer's offset in pixels.
    Vec2 offset{0.0F};
    /// How far the layer moves for each unit the camera moves, on each axis: 1 moves with the map, 0 stays
    /// on the screen, measured from TiledMap::parallaxOrigin.
    Vec2 parallax{1.0F};
    /// The color its tiles are multiplied by, from Tiled's sRGB "#AARRGGBB", as a linear Color.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The layer's place among all the map's tile, object and image layers, bottom first from 0: how layers
    /// of different kinds stack.
    u32 order = 0;
    /// The layer's custom properties.
    TiledProperties properties{};

    /// The gid at column `x`, row `y` of the layer (row 0 at the top): Tiled's tile start + (x, y).
    [[nodiscard]] u32 gid(u32 x, u32 y) const noexcept { return gids[(static_cast<usize>(y) * size.x) + x]; }
};

/// An object layer of a Tiled map: named points and shapes, such as spawn points. Its offset is not added to
/// the positions of its objects.
struct TiledObjectLayer {
    /// The layer's name, after its groups' (see TiledTileLayer).
    std::string name{};
    /// The objects, in the file's order.
    std::vector<TiledObject> objects{};
    /// Whether Tiled shows the layer.
    bool visible = true;
    /// How opaque its tile objects are drawn, from 0 to 1.
    f32 opacity = 1.0F;
    /// The layer's offset in pixels.
    Vec2 offset{0.0F};
    /// As TiledTileLayer::parallax.
    Vec2 parallax{1.0F};
    /// The color its tile objects are multiplied by, as TiledTileLayer::tint.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// As TiledTileLayer::order.
    u32 order = 0;
    /// The layer's custom properties.
    TiledProperties properties{};
};

/// An image layer of a Tiled map: one image, its top-left corner at `offset`, such as a sky behind the tiles.
struct TiledImageLayer {
    /// The layer's name, after its groups' (TiledTileLayer).
    std::string name{};
    /// The image's virtual path, resolved like a tileset's; empty for a layer without an image.
    std::string image{};
    /// Whether the image repeats along x, filling the view from side to side.
    bool repeatX = false;
    /// Whether the image repeats along y, filling the view from top to bottom.
    bool repeatY = false;
    /// Whether Tiled shows the layer.
    bool visible = true;
    /// How opaque the image is drawn, from 0 to 1.
    f32 opacity = 1.0F;
    /// The image's top-left corner in pixels.
    Vec2 offset{0.0F};
    /// As TiledTileLayer::parallax.
    Vec2 parallax{1.0F};
    /// As TiledTileLayer::tint.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// As TiledTileLayer::order.
    u32 order = 0;
    /// The layer's custom properties.
    TiledProperties properties{};
};

/// How a map's cells are laid out.
enum class TiledOrientation : u8 {
    /// Rectangles in rows and columns.
    Orthogonal,
    /// Diamonds: columns run down to the right and rows down to the left.
    Isometric,
    /// Diamonds in rows (or columns), every other one moved by half a tile: a rectangular map of diamonds.
    Staggered,
    /// Hexagons in rows (or columns), every other one moved by half a tile.
    Hexagonal,
};

/// Whether the rows (Y) or the columns (X) of a staggered or hexagonal map are moved.
enum class TiledStaggerAxis : u8 {
    X,
    Y
};

/// Whether the odd or the even rows (columns) of a staggered or hexagonal map are the moved ones, counting
/// from 0.
enum class TiledStaggerIndex : u8 {
    Odd,
    Even
};

/// A Tiled map of any orientation.
struct TiledMap {
    /// How the cells are laid out.
    TiledOrientation orientation = TiledOrientation::Orthogonal;
    /// Staggered and hexagonal maps: whether the rows or the columns are moved (Tiled's "staggeraxis").
    TiledStaggerAxis staggerAxis = TiledStaggerAxis::Y;
    /// Staggered and hexagonal maps: which rows or columns are moved (Tiled's "staggerindex").
    TiledStaggerIndex staggerIndex = TiledStaggerIndex::Odd;
    /// Hexagonal maps: the length in pixels of a hexagon's side that runs along the stagger axis
    /// ("hexsidelength"); 0 otherwise.
    u32 hexSideLength = 0;
    /// Width and height in tiles. In an infinite map, the size Tiled keeps for it, which bounds none of its
    /// layers; it still places the map's origin, as in a finite one.
    UVec2 size{0U};
    /// Whether Tiled saved the map as infinite: its tile layers in chunks, anywhere around tile (0, 0).
    bool infinite = false;
    /// Width and height of a tile in pixels.
    UVec2 tileSize{0U};
    /// The tilesets, in the file's order, each with the gids it covers.
    std::vector<TiledTileset> tilesets{};
    /// Each kind in the file's order, bottom layer first, with the layers of groups in their place; `order`
    /// stacks the kinds.
    std::vector<TiledTileLayer> tileLayers{};
    /// The object layers, as the tile layers.
    std::vector<TiledObjectLayer> objectLayers{};
    /// The image layers, as the tile layers.
    std::vector<TiledImageLayer> imageLayers{};
    /// The point of the map, in pixels, where layers of every parallax factor line up: with the view centered
    /// there, each layer is drawn at its offset.
    Vec2 parallaxOrigin{0.0F};
    /// The map's custom properties.
    TiledProperties properties{};

    /// The tileset `gid` belongs to; nullptr for 0 and for gids of no tileset.
    [[nodiscard]] const TiledTileset* tilesetOf(u32 gid) const noexcept;
    /// The first tile layer named `name`, with its groups ("background/hills"); nullptr if there is none.
    [[nodiscard]] const TiledTileLayer* findTileLayer(std::string_view name) const noexcept;
    /// The first object layer named `name`, with its groups; nullptr if there is none.
    [[nodiscard]] const TiledObjectLayer* findObjectLayer(std::string_view name) const noexcept;
    /// The first image layer named `name`, with its groups ("background/sky"); nullptr if there is none.
    [[nodiscard]] const TiledImageLayer* findImageLayer(std::string_view name) const noexcept;
};

/// Reads the bytes of another file by virtual path: external tilesets.
using TiledFileReader = std::function<Result<std::vector<std::byte>>(std::string_view virtualPath)>;

/// Parses the .tmj file at virtual path `mapPath` (relative paths in it are resolved against it), reading
/// external tilesets through `readFile`. Errors are InvalidData (malformed JSON, missing or wrong fields,
/// gids of no tileset) or Unsupported (features listed at the top of this header), with the layer and tile
/// or object they are about; errors of a tileset name its file.
[[nodiscard]] Result<TiledMap> parseTiledMap(std::span<const std::byte> bytes, std::string_view mapPath,
                                             const TiledFileReader& readFile);

/// Loads TiledMaps from .tmj files; external tilesets are read through the context's mount points.
class TiledMapLoader final : public AssetLoader<TiledMap> {
public:
    /// The name of the asset type, "Tiled map".
    [[nodiscard]] std::string_view typeName() const override { return "Tiled map"; }
    /// {"tmj"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<TiledMap> load(AssetLoadContext& context, std::span<const std::byte> bytes) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tmj"};
};

} // namespace teserra::assets
