#pragma once

// Tiled maps (docs/architecture/assets.md#tiled-maps): orthogonal maps saved by the Tiled editor in its JSON
// format (.tmj), with embedded or external (.tsj) tilesets, tile layers, objects (rectangles, ellipses,
// points, polygons, polylines, tiles and text) and custom properties. This is the map as Tiled describes it,
// in pixels with y down; the scene layer turns it into a Tilemap and a Tileset (<teserra/scene/tiled.hpp>).
//
//   registry.registerLoader<TiledMap>(std::make_unique<TiledMapLoader>());
//   Asset<TiledMap> level = registry.load<TiledMap>("assets://maps/level1.tmj");
//
// Unsupported features fail the load with an Error that names them: infinite maps, other orientations,
// compressed or base64 layer data, group and image layers and objects from templates.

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
    std::string name{};
    std::variant<bool, i64, f64, std::string> value{};

    friend bool operator==(const TiledProperty&, const TiledProperty&) = default;
};

/// The custom properties of a map, layer, object, tileset or tile, in the file's order.
struct TiledProperties {
    std::vector<TiledProperty> items{};

    /// The property named `name`, or nullptr.
    [[nodiscard]] const TiledProperty* find(std::string_view name) const noexcept;
    /// The value of a bool property named `name`; std::nullopt if there is none or it is not a bool.
    [[nodiscard]] std::optional<bool> getBool(std::string_view name) const noexcept;
    [[nodiscard]] std::optional<i64> getInt(std::string_view name) const noexcept;
    /// Floats, and ints converted.
    [[nodiscard]] std::optional<f64> getNumber(std::string_view name) const noexcept;
    [[nodiscard]] std::optional<std::string_view> getString(std::string_view name) const noexcept;
};

/// A frame of an animated tile (#757): another tile of the same tileset and how long it shows.
struct TiledFrame {
    /// The tile's index in its tileset, from 0.
    u32 tileId = 0;
    /// Seconds the frame shows (Tiled saves milliseconds).
    f32 seconds = 0.0F;
};

/// A tile of a tileset with custom properties (Tiled lists only those).
struct TiledTile {
    /// The tile's index in its tileset, from 0.
    u32 id = 0;
    TiledProperties properties{};
    /// The frames of an animated tile, in order; empty for a tile that does not move.
    std::vector<TiledFrame> animation{};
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
    std::string name{};
    /// The image's virtual path, resolved against the file that names it (resolveRelativePath()):
    /// "assets://tiles/terrain.png".
    std::string image{};
    UVec2 imageSize{0U};
    UVec2 tileSize{0U};
    /// Pixels around the grid and between its tiles.
    u32 margin = 0;
    u32 spacing = 0;
    u32 columns = 0;
    u32 tileCount = 0;
    /// The tiles with properties, by id.
    std::vector<TiledTile> tiles{};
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

/// A layer of tiles: width x height gids, row by row from the top row (Tiled's order), 0 for no tile.
struct TiledTileLayer {
    std::string name{};
    UVec2 size{0U};
    std::vector<u32> gids{};
    bool visible = true;
    f32 opacity = 1.0F;
    /// The layer's offset in pixels.
    Vec2 offset{0.0F};
    TiledProperties properties{};

    /// The gid at column `x`, row `y` (row 0 at the top).
    [[nodiscard]] u32 gid(u32 x, u32 y) const noexcept { return gids[(static_cast<usize>(y) * size.x) + x]; }
};

/// What an object of an object layer is: the shape Tiled draws it as.
enum class TiledObjectShape : u8 {
    Rectangle, ///< `size` from the top-left corner at `position`.
    Ellipse,   ///< The ellipse inside the rectangle of a Rectangle.
    Point,     ///< `position` alone; `size` is 0.
    Polygon,   ///< A closed shape through `points`, at least 3.
    Polyline,  ///< An open line through `points`, at least 2.
    Tile,      ///< The tile `gid`, drawn `size` large with its bottom-left corner at `position`.
    Text,      ///< The `text` in the rectangle of a Rectangle.
};

/// How the lines of a text object sit in its width.
enum class TiledTextAlign : u8 {
    Left,
    Center,
    Right,
    Justify,
};

/// Where the text of a text object sits in its height.
enum class TiledTextVerticalAlign : u8 {
    Top,
    Center,
    Bottom,
};

/// What a text object says and how Tiled draws it. Every field has Tiled's default when the file leaves it
/// out.
struct TiledText {
    /// The words, with `\n` between lines.
    std::string text{};
    /// The font's name as the author chose it in Tiled; the engine's fonts are not looked up by it.
    std::string fontFamily = "sans-serif";
    /// The font's size in pixels.
    f32 pixelSize = 16.0F;
    /// Whether the text breaks at the width of the object.
    bool wrap = false;
    /// The components in [0, 1] as Tiled writes them (sRGB); black by default.
    Color color{0.0F, 0.0F, 0.0F, 1.0F};
    /// Whether the text is bold.
    bool bold = false;
    /// Whether the text is italic.
    bool italic = false;
    /// Whether the text has a line under it.
    bool underline = false;
    /// Whether the text has a line through it.
    bool strikeout = false;
    /// Whether pairs of letters may sit closer together, as the font says.
    bool kerning = true;
    /// How the lines sit in the object's width (`halign`).
    TiledTextAlign horizontalAlign = TiledTextAlign::Left;
    /// Where the text sits in the object's height (`valign`).
    TiledTextVerticalAlign verticalAlign = TiledTextVerticalAlign::Top;
};

/// An object of an object layer, in pixels with y down from the map's top-left corner.
struct TiledObject {
    u32 id = 0;
    std::string name{};
    /// The object's class (Tiled 1.9+) or type.
    std::string type{};
    /// What Tiled draws it as, which says which of `size`, `points` and `gid` it uses.
    TiledObjectShape shape = TiledObjectShape::Rectangle;
    /// The rectangle's top-left corner; the first point of a polygon or polyline is often here. For a tile,
    /// the bottom-left corner, as Tiled places tile objects.
    Vec2 position{0.0F};
    Vec2 size{0.0F};
    /// The points of a polygon or polyline, relative to `position`; empty for the other shapes.
    std::vector<Vec2> points{};
    /// The tile of a tile object, with Tiled's flip flags in its top bits (kTiledGidFlipX...); 0 for the
    /// other shapes.
    u32 gid = 0;
    /// The words of a text object; empty for the other shapes.
    TiledText text{};
    /// Degrees, clockwise, around `position`.
    f32 rotation = 0.0F;
    bool visible = true;
    TiledProperties properties{};
};

/// An object layer of a Tiled map: named points and shapes, such as spawn points.
struct TiledObjectLayer {
    std::string name{};
    std::vector<TiledObject> objects{};
    bool visible = true;
    TiledProperties properties{};
};

/// An orthogonal, finite Tiled map.
struct TiledMap {
    /// Width and height in tiles.
    UVec2 size{0U};
    /// Width and height of a tile in pixels.
    UVec2 tileSize{0U};
    std::vector<TiledTileset> tilesets{};
    /// In the file's order, bottom layer first.
    std::vector<TiledTileLayer> tileLayers{};
    std::vector<TiledObjectLayer> objectLayers{};
    TiledProperties properties{};

    /// The tileset `gid` belongs to; nullptr for 0 and for gids of no tileset.
    [[nodiscard]] const TiledTileset* tilesetOf(u32 gid) const noexcept;
    [[nodiscard]] const TiledTileLayer* findTileLayer(std::string_view name) const noexcept;
    [[nodiscard]] const TiledObjectLayer* findObjectLayer(std::string_view name) const noexcept;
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
    [[nodiscard]] std::string_view typeName() const override { return "Tiled map"; }
    /// {"tmj"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<TiledMap> load(AssetLoadContext& context, std::span<const std::byte> bytes) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tmj"};
};

} // namespace teserra::assets
