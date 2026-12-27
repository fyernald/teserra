#pragma once

// Sprite sheets (docs/architecture/assets.md#sprite-sheets): named rectangular regions of one texture, with
// their size in world units from pixelsPerUnit (ADR-0024).
//
//   Asset<Texture> texture = assets.load<Texture>("assets://sprites/characters.png");
//   SpriteSheet sheet = *SpriteSheet::grid(texture, {.cellSize = {16, 16}, .namePrefix = "hero"});
//   const usize walk = *sheet.find("hero3");
//   sprite.uv = sheet.uv(walk);            // top-left origin
//   sprite.size = sheet.worldSize(walk);   // {1, 1} at 16 pixels per unit
//
// Sheets can also be files, loaded as assets (SpriteSheetLoader):
//
//   Asset<SpriteSheet> heroes = assets.load<SpriteSheet>("assets://sprites/characters.tsheet");
//
// An Aseprite JSON export loads as a sheet too, and brings its frame tags along as clips():
//
//   Asset<SpriteSheet> hero = assets.load<SpriteSheet>("assets://sprites/hero.aseprite.json");
//   const SheetClip* walk = hero.get().findClip("walk");
//
// So do the files Aseprite saves (AsepriteLoader), with their tags as clips, and a texture atlas
// (AtlasLoader): many images packed into one texture when it loads.
//
//   Asset<SpriteSheet> knight = assets.load<SpriteSheet>("assets://sprites/knight.aseprite");
//   Asset<SpriteSheet> icons = assets.load<SpriteSheet>("assets://ui/icons.tatlas");

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/rhi/device.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// A named rectangle of a sprite sheet's texture, in texels with the origin at the top-left corner.
struct SpriteRegion {
    /// The region's name, which finds it in the sheet.
    std::string name;
    /// Top-left texel.
    UVec2 position{0U};
    /// Width and height in texels.
    UVec2 size{0U};
    /// Nine-slice borders in texels (left, top, right, bottom), from a sheet file's "border"; all zero
    /// without.
    std::array<u32, 4> border{};

    /// Whether the name, the rectangle and the border are equal.
    friend bool operator==(const SpriteRegion&, const SpriteRegion&) = default;
};

/// The UVs of the `size` texels at `position` in a texture of `textureSize` texels, top-left origin
/// (ADR-0024). The texture size must not be zero.
[[nodiscard]] UvRect regionUv(UVec2 textureSize, UVec2 position, UVec2 size) noexcept;

/// Cells of equal size, laid out in rows from the top left of the texture.
struct SpriteGrid {
    /// Width and height of a cell in texels; not zero.
    UVec2 cellSize{0U};
    /// Texels before the first cell, from the left and top edges.
    UVec2 margin{0U};
    /// Texels between neighboring cells, horizontally and vertically.
    UVec2 spacing{0U};
    /// Number of cells, row by row; 0 takes every cell that fits whole.
    u32 count = 0;
    /// Cells are named "<namePrefix><index>", counting from 0: "hero0", "hero1", ...
    std::string_view namePrefix{};
};

/// The regions of the cells of `grid` in an image of `size` texels, row by row from the top left, named
/// "<namePrefix><index>": what SpriteSheet::grid() cuts from a texture of that size.
///
/// Errors: InvalidArgument (a zero cell size, or more cells asked for than fit).
[[nodiscard]] Result<std::vector<SpriteRegion>> gridRegions(UVec2 size, const SpriteGrid& grid);

/// Default texels per world unit: 16-pixel art fills one unit.
inline constexpr f32 kDefaultPixelsPerUnit = 16.0F;

/// How an animation goes on after its last frame.
enum class AnimationMode : u8 {
    Loop,     ///< back to the first frame
    Once,     ///< stops on the last frame
    PingPong, ///< backwards to the first frame, then forwards again
};

/// An animation a sheet file brings along, such as an Aseprite frame tag.
struct SheetClip {
    /// The clip's name.
    std::string name;
    /// Region indices, in the order played.
    std::vector<u32> frames;
    /// Seconds each frame shows; one per frame.
    std::vector<f32> durations;
    /// What the clip does after its last frame.
    AnimationMode mode = AnimationMode::Loop;

    /// Whether every member is equal.
    friend bool operator==(const SheetClip&, const SheetClip&) = default;
};

/// Named regions of one texture. Region indices are stable: they follow the order of the regions given.
/// The sheet holds its texture: while it lives, the texture stays loaded. Region rectangles are texels of the
/// texture the sheet was made for; when the texture is a fallback (its file is missing), every region shows
/// the whole fallback.
class SpriteSheet {
public:
    /// A sheet of `regions` of `texture`. `pixelsPerUnit` must be positive.
    SpriteSheet(assets::Asset<Texture> texture, std::vector<SpriteRegion> regions,
                f32 pixelsPerUnit = kDefaultPixelsPerUnit, std::vector<SheetClip> clips = {});

    /// A sheet of the cells of `grid`, which needs a ready texture to know its size.
    ///
    /// Errors: InvalidArgument (a zero cell size, a `pixelsPerUnit` that is not positive, or more cells
    /// asked for than fit), NotFound (the texture is not ready: null or failed without a fallback). A
    /// fallback texture gives the asked-for `count` cells (at least one), each showing the whole fallback.
    [[nodiscard]] static Result<SpriteSheet> grid(assets::Asset<Texture> texture, const SpriteGrid& grid,
                                                  f32 pixelsPerUnit = kDefaultPixelsPerUnit);

    /// The texture the regions cut, kept loaded by the sheet.
    [[nodiscard]] const assets::Asset<Texture>& texture() const noexcept { return m_texture; }
    /// How many texels make one world unit, for sprites cut from the sheet.
    [[nodiscard]] f32 pixelsPerUnit() const noexcept { return m_pixelsPerUnit; }
    /// The regions, in the order they were defined.
    [[nodiscard]] std::span<const SpriteRegion> regions() const noexcept { return m_regions; }

    /// The index of the first region named `name`, or std::nullopt.
    [[nodiscard]] std::optional<usize> find(std::string_view name) const noexcept;

    /// The animations the sheet's file brought along; empty for sheets made in code or from .tsheet files.
    [[nodiscard]] std::span<const SheetClip> clips() const noexcept { return m_clips; }
    /// The first clip named `name`, or nullptr.
    [[nodiscard]] const SheetClip* findClip(std::string_view name) const noexcept;

    /// The UVs of region `region` (asserted to exist); the whole texture when it is a fallback or not ready.
    [[nodiscard]] UvRect uv(usize region) const;

    /// The size of region `region` in world units: its texels divided by pixelsPerUnit().
    [[nodiscard]] Vec2 worldSize(usize region) const;

private:
    assets::Asset<Texture> m_texture;
    std::vector<SpriteRegion> m_regions;
    f32 m_pixelsPerUnit;
    std::vector<SheetClip> m_clips;
};

/// The indices of the regions of `sheet` whose names start with `prefix`, in the sheet's order:
/// regionsNamed(sheet, "walk") for "walk0", "walk1", ...
[[nodiscard]] std::vector<u32> regionsNamed(const SpriteSheet& sheet, std::string_view prefix);

/// Loads SpriteSheets from sheet files (`.tsheet`; `.json` too, for Aseprite exports and files made before
/// docs/adr/0039): the texture, loaded as a dependency, and either a grid or a list of named regions, in
/// texels from the top-left corner.
///
///     {"texture": "characters.png", "pixelsPerUnit": 16,
///      "grid": {"cellSize": [16, 16], "margin": [0, 0], "spacing": [0, 0], "count": 0, "namePrefix":
///      "hero"}}
///
///     {"texture": "characters.png",
///      "regions": [{"name": "idle", "position": [0, 0], "size": [16, 32]}]}
///
/// An Aseprite JSON export (`--format json-array`, without trimming or rotation) is recognized by its "meta"
/// and "frames": the image beside it is the texture, each frame a region named by its "filename", and each of
/// its frame tags a SheetClip with the frames' durations. Reloading a sheet file replaces the sheet in place.
///
/// A region, or the grid for every cell, may give nine-slice borders in texels, "border": [left, top, right,
/// bottom] (scene::UiNineSlice).
///
/// "texture" is a virtual path or a path relative to the sheet file. "pixelsPerUnit" (default 16), and the
/// grid's "margin", "spacing", "count" and "namePrefix" are optional. A missing texture gives its fallback,
/// as in code. Errors (InvalidData) name the field: malformed JSON, missing or mistyped fields, both or
/// neither of "grid" and "regions", and regions outside the texture.
class SpriteSheetLoader final : public assets::AssetLoader<SpriteSheet> {
public:
    /// The name of the asset type, "Sprite sheet".
    [[nodiscard]] std::string_view typeName() const override { return "Sprite sheet"; }
    /// {"tsheet", "json"}: asset types are part of the key, so other JSON assets have their own loaders.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<SpriteSheet> load(assets::AssetLoadContext& context,
                                           std::span<const std::byte> bytes) override;
    /// Names the texture as a dependency, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Reads the changed file into `asset`; on failure `asset` keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      SpriteSheet& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"tsheet", "json"};
};

/// Loads SpriteSheets from texture atlas files (`.tatlas`, ADR-0049): images packed into one texture when the
/// atlas loads, each a region named after its file (or its "name"), or cut by a "grid" into cells named
/// "<namePrefix><index>" (the image's name by default), so sprites from many images draw in one batch.
///
///     {"images": ["coin.png", "gem.png",
///                 {"path": "hero_walk.png", "grid": {"cellSize": [16, 16]}},
///                 {"path": "panel.png", "name": "panel", "border": [4, 4, 4, 4]}],
///      "padding": 1, "extrude": 0, "maxSize": 4096, "pixelsPerUnit": 16}
///
/// Image paths are virtual paths or relative to the atlas file. "padding" (default 1), "extrude" (default 0)
/// and "maxSize" (default 4096) are assets::AtlasSettings. A grid has the fields of a sheet file's grid,
/// and "border" the nine-slice borders of the image's regions. The atlas's import settings (`.tmeta`)
/// make its texture linear or mipmapped, as a PNG's do.
///
/// Reloading the atlas file packs it again, with the images as they are then, and replaces the sheet in
/// place; a sprite made from it before keeps the old texture and UVs until it is made again. Errors name the
/// image or the field: InvalidData (malformed JSON, missing or mistyped fields, two regions of one name, an
/// image that is not a PNG), NotFound (a missing image), Unsupported (images that do not fit in maxSize).
class AtlasLoader final : public assets::AssetLoader<SpriteSheet> {
public:
    /// `device` must outlive the loader and the textures it makes.
    explicit AtlasLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Texture atlas".
    [[nodiscard]] std::string_view typeName() const override { return "Texture atlas"; }
    /// {"tatlas"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<SpriteSheet> load(assets::AssetLoadContext& context,
                                           std::span<const std::byte> bytes) override;
    /// Reads, decodes and packs the images, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Packs the atlas again into `asset`; on failure `asset` keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      SpriteSheet& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tatlas"};

    rhi::Device* m_device;
};

/// Loads SpriteSheets from the files Aseprite saves (`.aseprite`, `.ase`; assets::readAseprite()), with no
/// export: each frame, its visible layers composed, is a region named "<file name><index>" ("hero0" for
/// frame 0 of hero.aseprite), each frame tag a SheetClip with the frames' durations, and each slice a region
/// of its name with its nine-slice borders, cut from the frame of its first key. The frames are packed into
/// one texture as an atlas is (padding 1); the file's import settings (`.tmeta`) make it linear or
/// mipmapped. `pixelsPerUnit` is the default 16.
///
/// Saving the file in Aseprite reloads the sheet in place (with hot reload on), as for an atlas: sprites made
/// from it before keep the old texture and UVs until they are made again, and animations that look their
/// frames up each time show the new ones.
class AsepriteLoader final : public assets::AssetLoader<SpriteSheet> {
public:
    /// `device` must outlive the loader and the textures it makes.
    explicit AsepriteLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Aseprite file".
    [[nodiscard]] std::string_view typeName() const override { return "Aseprite file"; }
    /// {"aseprite", "ase"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<SpriteSheet> load(assets::AssetLoadContext& context,
                                           std::span<const std::byte> bytes) override;
    /// Composes and packs the frames, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Reads the saved file into `asset`; on failure `asset` keeps what it had.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      SpriteSheet& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"aseprite", "ase"};

    rhi::Device* m_device;
};

} // namespace teserra::renderer
