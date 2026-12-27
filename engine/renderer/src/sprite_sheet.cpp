#include <teserra/renderer/sprite_sheet.hpp>

#include <teserra/assets/aseprite.hpp>
#include <teserra/assets/atlas.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/assets/json.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/assert.hpp>

#include <algorithm>
#include <format>
#include <functional>
#include <limits>
#include <string>
#include <utility>

namespace teserra::renderer {

namespace {

Unexpected invalidSheet(std::string_view message) {
    return Unexpected(
        Error{.code = ErrorCode::InvalidData, .module = Module::Renderer, .message = std::string(message)});
}

// A [x, y] pair of non-negative integers; `fallback` if it is missing and optional.
Result<UVec2> readPair(assets::JsonValue object, std::string_view key, std::string_view context,
                       std::optional<UVec2> fallback = std::nullopt) {
    const assets::JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return *fallback;
    }
    std::array<i64, 2> numbers{-1, -1};
    usize index = 0;
    value.forEach([&](assets::JsonValue element) {
        if (index < 2) {
            numbers[index] = element.asInt().value_or(-1);
        }
        ++index;
    });
    constexpr auto kMax = static_cast<i64>(1U << 20U);
    if (!value.isArray() || index != 2 || numbers[0] < 0 || numbers[1] < 0 || numbers[0] > kMax ||
        numbers[1] > kMax) {
        return invalidSheet(
            std::format("{}'{}' must be an array of two non-negative integers", context, key));
    }
    return UVec2{static_cast<u32>(numbers[0]), static_cast<u32>(numbers[1])};
}

// The optional "border": [left, top, right, bottom] of a region or a grid.
Result<std::array<u32, 4>> readBorder(assets::JsonValue object, std::string_view context) {
    std::array<u32, 4> border{};
    const assets::JsonValue value = object["border"];
    if (!value.exists()) {
        return border;
    }
    usize index = 0;
    bool valid = value.isArray() && value.size() == 4;
    value.forEach([&](assets::JsonValue element) {
        const i64 texels = element.asInt().value_or(-1);
        valid = valid && texels >= 0 && texels <= (1 << 20);
        if (valid && index < border.size()) {
            border[index++] = static_cast<u32>(texels);
        }
        return valid;
    });
    if (!valid) {
        return invalidSheet(std::format("{}'border' must be [left, top, right, bottom] texels", context));
    }
    return border;
}

// Cells of `cell` texels with `spacing` between them that fit whole in `available` texels.
[[nodiscard]] u32 cellsThatFit(u32 available, u32 cell, u32 spacing) noexcept {
    if (available < cell) {
        return 0;
    }
    return (available - cell) / (cell + spacing) + 1;
}

// The optional "pixelsPerUnit" of a sheet or an atlas file.
Result<f32> readPixelsPerUnit(assets::JsonValue root) {
    if (!root["pixelsPerUnit"].exists()) {
        return kDefaultPixelsPerUnit;
    }
    const std::optional<f64> value = root["pixelsPerUnit"].asNumber();
    if (!value || !(*value > 0.0)) {
        return invalidSheet("'pixelsPerUnit' must be a positive number");
    }
    return static_cast<f32>(*value);
}

// A sheet file's "grid" and the nine-slice border of its cells.
struct SheetGrid {
    SpriteGrid grid;
    std::array<u32, 4> border{};
};

// The "grid" object `grid` of a sheet or an atlas image; `defaultPrefix` names the cells without a
// "namePrefix" (a string that outlives the grid, as the JSON document's strings do).
Result<SheetGrid> readGrid(assets::JsonValue grid, std::string_view defaultPrefix) {
    if (!grid.isObject()) {
        return invalidSheet(std::format("'grid' must be an object, not {}", grid.typeName()));
    }
    TESERRA_TRY_ASSIGN(const UVec2 cellSize, readPair(grid, "cellSize", "grid: "));
    TESERRA_TRY_ASSIGN(const UVec2 margin, readPair(grid, "margin", "grid: ", UVec2{0U}));
    TESERRA_TRY_ASSIGN(const UVec2 spacing, readPair(grid, "spacing", "grid: ", UVec2{0U}));
    const std::optional<i64> count = grid["count"].exists() ? grid["count"].asInt() : std::optional<i64>(0);
    if (!count || *count < 0 || *count > std::numeric_limits<i32>::max()) {
        return invalidSheet("grid: 'count' must be a non-negative integer");
    }
    const std::optional<std::string_view> prefix =
        grid["namePrefix"].exists() ? grid["namePrefix"].asString() : std::optional(defaultPrefix);
    if (!prefix) {
        return invalidSheet("grid: 'namePrefix' must be a string");
    }
    TESERRA_TRY_ASSIGN(const auto border, readBorder(grid, "grid: "));
    return SheetGrid{.grid = {.cellSize = cellSize,
                              .margin = margin,
                              .spacing = spacing,
                              .count = static_cast<u32>(*count),
                              .namePrefix = *prefix},
                     .border = border};
}

// The clip of Aseprite tag `tag`, whose frames show for `durations` seconds: forward and reverse tags loop,
// ping-pong tags ping-pong (a reversed one starts from its last frame), and a tag played once plays once.
SheetClip clipOfTag(const assets::AsepriteTag& tag, std::span<const f32> durations) {
    const bool reverse = tag.direction == assets::AsepriteDirection::Reverse ||
                         tag.direction == assets::AsepriteDirection::PingPongReverse;
    const bool pingPong = tag.direction == assets::AsepriteDirection::PingPong ||
                          tag.direction == assets::AsepriteDirection::PingPongReverse;
    SheetClip clip{.name = tag.name,
                   .frames = {},
                   .durations = {},
                   .mode = tag.repeat == 1 ? AnimationMode::Once
                                           : (pingPong ? AnimationMode::PingPong : AnimationMode::Loop)};
    for (u32 index = tag.from; index <= tag.to; ++index) {
        const u32 frame = reverse ? tag.to - (index - tag.from) : index;
        clip.frames.push_back(frame);
        clip.durations.push_back(durations[frame]);
    }
    return clip;
}

// The "frames" and "meta" of an Aseprite export in the array format.
Result<SpriteSheet> loadAseprite(assets::AssetLoadContext& context, assets::JsonValue root) {
    const assets::JsonValue meta = root["meta"];
    const assets::JsonValue frames = root["frames"];
    if (!frames.isArray()) {
        return invalidSheet("Aseprite: 'frames' must be an array (export with --format json-array)");
    }
    const std::optional<std::string_view> image = meta["image"].asString();
    if (!image) {
        return invalidSheet("Aseprite: 'meta.image' must be a string");
    }
    TESERRA_TRY_ASSIGN(const std::string resolved, assets::resolveRelativePath(context.path(), *image));
    assets::Asset<Texture> texture = context.load<Texture>(resolved);
    const std::optional<UVec2> textureSize =
        texture.isLoaded() ? std::optional<UVec2>(texture.get().size()) : std::nullopt;

    std::vector<SpriteRegion> regions;
    std::vector<f32> durations;
    Result<void> result;
    frames.forEach([&](assets::JsonValue item) {
        const std::string where = std::format("Aseprite frame {}: ", regions.size());
        const assets::JsonValue rect = item["frame"];
        const std::optional<i64> x = rect["x"].asInt();
        const std::optional<i64> y = rect["y"].asInt();
        const std::optional<i64> w = rect["w"].asInt();
        const std::optional<i64> h = rect["h"].asInt();
        constexpr auto kMax = static_cast<i64>(1U << 20U);
        if (!x || !y || !w || !h || *x < 0 || *y < 0 || *w <= 0 || *h <= 0 || *x > kMax || *y > kMax ||
            *w > kMax || *h > kMax) {
            result = invalidSheet(std::format("{}'frame' needs x, y, w and h in texels", where));
            return false;
        }
        if (item["rotated"].asBool().value_or(false) || item["trimmed"].asBool().value_or(false)) {
            result = invalidSheet(std::format("{}export without rotation and trimming", where));
            return false;
        }
        const std::optional<i64> milliseconds = item["duration"].asInt();
        if (!milliseconds || *milliseconds <= 0) {
            result = invalidSheet(std::format("{}'duration' must be a positive integer", where));
            return false;
        }
        SpriteRegion region{.name = std::string(item["filename"].asString().value_or("")),
                            .position = {static_cast<u32>(*x), static_cast<u32>(*y)},
                            .size = {static_cast<u32>(*w), static_cast<u32>(*h)}};
        if (textureSize && (region.position.x + region.size.x > textureSize->x ||
                            region.position.y + region.size.y > textureSize->y)) {
            result = invalidSheet(
                std::format("{}outside the {}x{} texture", where, textureSize->x, textureSize->y));
            return false;
        }
        regions.push_back(std::move(region));
        durations.push_back(static_cast<f32>(*milliseconds) / 1000.0F);
        return true;
    });
    TESERRA_TRY(result);

    std::vector<SheetClip> clips;
    meta["frameTags"].forEach([&](assets::JsonValue tag) {
        const std::optional<std::string_view> name = tag["name"].asString();
        const std::optional<i64> from = tag["from"].asInt();
        const std::optional<i64> to = tag["to"].asInt();
        if (!name || !from || !to || *from < 0 || *to < *from || *to >= static_cast<i64>(regions.size())) {
            result = invalidSheet(std::format(
                "Aseprite frame tag {} needs a name and a 'from' and 'to' within the frames", clips.size()));
            return false;
        }
        const std::string_view direction = tag["direction"].asString().value_or("forward");
        const assets::AsepriteTag read{
            .name = std::string(*name),
            .from = static_cast<u32>(*from),
            .to = static_cast<u32>(*to),
            .direction = direction == "reverse"            ? assets::AsepriteDirection::Reverse
                         : direction == "pingpong"         ? assets::AsepriteDirection::PingPong
                         : direction == "pingpong_reverse" ? assets::AsepriteDirection::PingPongReverse
                                                           : assets::AsepriteDirection::Forward,
            .repeat = tag["repeat"].asString() == std::optional<std::string_view>("1") ? 1U : 0U};
        SheetClip clip = clipOfTag(read, durations);
        clips.push_back(std::move(clip));
        return true;
    });
    TESERRA_TRY(result);
    return SpriteSheet(std::move(texture), std::move(regions), kDefaultPixelsPerUnit, std::move(clips));
}

} // namespace

UvRect regionUv(UVec2 textureSize, UVec2 position, UVec2 size) noexcept {
    TESERRA_ASSERT(textureSize.x != 0 && textureSize.y != 0, "regionUv() of a texture without texels");
    const Vec2 texels{textureSize};
    return {.min = Vec2{position} / texels, .max = Vec2{position + size} / texels};
}

SpriteSheet::SpriteSheet(assets::Asset<Texture> texture, std::vector<SpriteRegion> regions, f32 pixelsPerUnit,
                         std::vector<SheetClip> clips)
    : m_texture(std::move(texture)),
      m_regions(std::move(regions)),
      m_pixelsPerUnit(pixelsPerUnit),
      m_clips(std::move(clips)) {
    TESERRA_ASSERT(pixelsPerUnit > 0.0F, "A sprite sheet needs a positive pixelsPerUnit, not {}",
                   pixelsPerUnit);
}

Result<std::vector<SpriteRegion>> gridRegions(UVec2 size, const SpriteGrid& grid) {
    if (grid.cellSize.x == 0 || grid.cellSize.y == 0) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "A sprite grid needs cells of at least 1x1 texels");
    }
    const UVec2 available{size.x > grid.margin.x ? size.x - grid.margin.x : 0U,
                          size.y > grid.margin.y ? size.y - grid.margin.y : 0U};
    const u32 columns = cellsThatFit(available.x, grid.cellSize.x, grid.spacing.x);
    const u32 rows = cellsThatFit(available.y, grid.cellSize.y, grid.spacing.y);
    const u32 fitting = columns * rows;
    if (grid.count > fitting) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "A {}x{} texture has room for {} cells of {}x{} texels, not {}", size.x, size.y, fitting,
                    grid.cellSize.x, grid.cellSize.y, grid.count);
    }
    const u32 count = grid.count == 0 ? fitting : grid.count;
    std::vector<SpriteRegion> regions;
    regions.reserve(count);
    for (u32 index = 0; index < count; ++index) {
        const UVec2 cell{index % columns, index / columns};
        regions.push_back({
            .name = std::format("{}{}", grid.namePrefix, index),
            .position = grid.margin + cell * (grid.cellSize + grid.spacing),
            .size = grid.cellSize,
        });
    }
    return regions;
}

Result<SpriteSheet> SpriteSheet::grid(assets::Asset<Texture> texture, const SpriteGrid& grid,
                                      f32 pixelsPerUnit) {
    if (grid.cellSize.x == 0 || grid.cellSize.y == 0) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "A sprite grid needs cells of at least 1x1 texels");
    }
    if (!(pixelsPerUnit > 0.0F)) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "A sprite sheet needs a positive pixelsPerUnit, not {}", pixelsPerUnit);
    }
    if (!texture.isReady()) {
        return fail(ErrorCode::NotFound, Module::Renderer, "The texture of the sprite grid is not loaded");
    }

    if (!texture.isFallback()) {
        TESERRA_TRY_ASSIGN(std::vector<SpriteRegion> regions, gridRegions(texture.get().size(), grid));
        return SpriteSheet(std::move(texture), std::move(regions), pixelsPerUnit);
    }
    // The real size is unknown: make the cells that were asked for, each showing the whole fallback.
    const u32 count = std::max(grid.count, 1U);
    std::vector<SpriteRegion> regions;
    regions.reserve(count);
    for (u32 index = 0; index < count; ++index) {
        regions.push_back({
            .name = std::format("{}{}", grid.namePrefix, index),
            .position = grid.margin + UVec2{index, 0U} * (grid.cellSize + grid.spacing),
            .size = grid.cellSize,
        });
    }
    return SpriteSheet(std::move(texture), std::move(regions), pixelsPerUnit);
}

std::optional<usize> SpriteSheet::find(std::string_view name) const noexcept {
    const auto found = std::ranges::find(m_regions, name, &SpriteRegion::name);
    return found != m_regions.end() ? std::optional<usize>(static_cast<usize>(found - m_regions.begin()))
                                    : std::nullopt;
}

const SheetClip* SpriteSheet::findClip(std::string_view name) const noexcept {
    const auto found = std::ranges::find(m_clips, name, &SheetClip::name);
    return found != m_clips.end() ? &*found : nullptr;
}

std::vector<u32> regionsNamed(const SpriteSheet& sheet, std::string_view prefix) {
    std::vector<u32> indices;
    const std::span<const SpriteRegion> regions = sheet.regions();
    for (usize index = 0; index < regions.size(); ++index) {
        if (std::string_view(regions[index].name).starts_with(prefix)) {
            indices.push_back(static_cast<u32>(index));
        }
    }
    return indices;
}

UvRect SpriteSheet::uv(usize region) const {
    TESERRA_ASSERT(region < m_regions.size(), "Sprite sheet region {} of {}", region, m_regions.size());
    if (!m_texture.isLoaded()) {
        return {};
    }
    const SpriteRegion& rect = m_regions[region];
    return regionUv(m_texture.get().size(), rect.position, rect.size);
}

Vec2 SpriteSheet::worldSize(usize region) const {
    TESERRA_ASSERT(region < m_regions.size(), "Sprite sheet region {} of {}", region, m_regions.size());
    return Vec2{m_regions[region].size} / m_pixelsPerUnit;
}

Result<assets::PreparedAsset> SpriteSheetLoader::prepare(const assets::AssetPrepareContext& context,
                                                         std::span<const std::byte> bytes) const {
    // Only the path of the texture: load() reports what is wrong with a file.
    if (const Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes)) {
        const assets::JsonValue root = document->root();
        const std::optional<std::string_view> path = root["meta"].isObject() && root["frames"].exists()
                                                         ? root["meta"]["image"].asString()
                                                         : root["texture"].asString();
        if (path) {
            if (const Result<std::string> resolved = assets::resolveRelativePath(context.path(), *path)) {
                context.dependsOn<Texture>(*resolved);
            }
        }
    }
    return assets::PreparedAsset{};
}

Result<SpriteSheet> SpriteSheetLoader::load(assets::AssetLoadContext& context,
                                            std::span<const std::byte> bytes) {
    Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes);
    if (!document) {
        return Unexpected(Error{
            .code = document.error().code, .module = Module::Renderer, .message = document.error().message});
    }
    const assets::JsonValue root = document->root();
    if (!root.isObject()) {
        return invalidSheet(std::format("A sprite sheet file holds an object, not {}", root.typeName()));
    }
    if (root["meta"].isObject() && root["frames"].exists()) {
        return loadAseprite(context, root);
    }

    const std::optional<std::string_view> texturePath = root["texture"].asString();
    if (!texturePath) {
        return invalidSheet(std::format("'texture' must be a string, not {}", root["texture"].typeName()));
    }
    TESERRA_TRY_ASSIGN(const f32 pixelsPerUnit, readPixelsPerUnit(root));
    const assets::JsonValue grid = root["grid"];
    const assets::JsonValue regions = root["regions"];
    if (grid.exists() == regions.exists()) {
        return invalidSheet("A sprite sheet has either 'grid' or 'regions'");
    }

    TESERRA_TRY_ASSIGN(const std::string resolved, assets::resolveRelativePath(context.path(), *texturePath));
    assets::Asset<Texture> texture = context.load<Texture>(resolved);

    if (grid.exists()) {
        TESERRA_TRY_ASSIGN(const SheetGrid parsed, readGrid(grid, ""));
        const std::array<u32, 4> border = parsed.border;
        Result<SpriteSheet> sheet = SpriteSheet::grid(std::move(texture), parsed.grid, pixelsPerUnit);
        if (!sheet && sheet.error().code == ErrorCode::InvalidArgument) {
            return invalidSheet(std::format("grid: {}", sheet.error().message));
        }
        if (sheet && border != std::array<u32, 4>{}) {
            std::vector<SpriteRegion> bordered(sheet->regions().begin(), sheet->regions().end());
            for (SpriteRegion& region : bordered) {
                region.border = border;
            }
            return SpriteSheet(sheet->texture(), std::move(bordered), pixelsPerUnit);
        }
        return sheet;
    }

    if (!regions.isArray()) {
        return invalidSheet(std::format("'regions' must be an array, not {}", regions.typeName()));
    }
    // Regions are checked against the texture they were made for; a fallback has another size.
    const std::optional<UVec2> textureSize =
        texture.isLoaded() ? std::optional<UVec2>(texture.get().size()) : std::nullopt;
    std::vector<SpriteRegion> list;
    list.reserve(regions.size());
    Result<void> result;
    regions.forEach([&](assets::JsonValue item) {
        const std::string where = std::format("region {}: ", list.size());
        const std::optional<std::string_view> name = item["name"].asString();
        if (!name) {
            result = invalidSheet(std::format("{}'name' must be a string", where));
            return false;
        }
        Result<UVec2> position = readPair(item, "position", where);
        Result<UVec2> size = position ? readPair(item, "size", where) : Result<UVec2>(UVec2{0U});
        if (!position || !size) {
            result = Unexpected(position ? size.error() : position.error());
            return false;
        }
        if (size->x == 0 || size->y == 0) {
            result = invalidSheet(std::format("region '{}' has no texels", *name));
            return false;
        }
        if (textureSize &&
            (position->x + size->x > textureSize->x || position->y + size->y > textureSize->y)) {
            result = invalidSheet(std::format("region '{}' ({}, {}; {}x{}) is outside the {}x{} texture",
                                              *name, position->x, position->y, size->x, size->y,
                                              textureSize->x, textureSize->y));
            return false;
        }
        const Result<std::array<u32, 4>> border = readBorder(item, where);
        if (!border) {
            result = Unexpected(border.error());
            return false;
        }
        list.push_back({.name = std::string(*name), .position = *position, .size = *size, .border = *border});
        return true;
    });
    TESERRA_TRY(result);
    return SpriteSheet(std::move(texture), std::move(list), pixelsPerUnit);
}

Result<void> SpriteSheetLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                       SpriteSheet& asset) {
    TESERRA_TRY_ASSIGN(SpriteSheet next, load(context, bytes));
    asset = std::move(next);
    return {};
}

namespace {

// The optional non-negative integer `key` of an atlas file, at most `largest`.
Result<u32> readAtlasCount(assets::JsonValue root, std::string_view key, u32 fallback, u32 largest) {
    if (!root[key].exists()) {
        return fallback;
    }
    const std::optional<i64> value = root[key].asInt();
    if (!value || *value < 0 || *value > i64{largest}) {
        return invalidSheet(std::format("'{}' must be an integer from 0 to {}", key, largest));
    }
    return static_cast<u32>(*value);
}

// The name of the image at `path` without its folders and extension: "hero" for "sprites/hero.png".
std::string_view stemOf(std::string_view path) noexcept {
    const usize slash = path.find_last_of('/');
    std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    const usize dot = name.find_last_of('.');
    return dot == std::string_view::npos || dot == 0 ? name : name.substr(0, dot);
}

// What an atlas file packs: the images cut into the regions sprites use, in the file's order.
struct AtlasSources {
    std::vector<assets::ImageData> images;
    std::vector<SpriteRegion> regions; // positions are filled once packed
};

// Reads image `entry` of the atlas at context.path() and adds its regions to `sources`. The context is that
// of a load or of a load's prepare(), on the loading thread.
template <typename Context>
Result<void> addAtlasImage(const Context& context, assets::JsonValue entry, usize index,
                           AtlasSources& sources) {
    const std::string where = std::format("image {}: ", index);
    const assets::JsonValue pathValue = entry.isString() ? entry : entry["path"];
    const std::optional<std::string_view> path = pathValue.asString();
    if (!path || (!entry.isString() && !entry.isObject())) {
        return invalidSheet(std::format("{}an image is a path or an object with a 'path'", where));
    }
    const std::optional<std::string_view> name =
        entry["name"].exists() ? entry["name"].asString() : std::optional(stemOf(*path));
    if (!name) {
        return invalidSheet(std::format("{}'name' must be a string", where));
    }
    TESERRA_TRY_ASSIGN(const std::string resolved, assets::resolveRelativePath(context.path(), *path));
    Result<std::vector<std::byte>> bytes = context.readFile(resolved);
    if (!bytes) {
        return Unexpected(
            Error{.code = bytes.error().code,
                  .module = Module::Renderer,
                  .message = std::format("{}cannot read '{}': {}", where, resolved, bytes.error().message)});
    }
    Result<assets::ImageData> image = assets::decodeImage(*bytes);
    if (!image) {
        return invalidSheet(std::format("{}'{}': {}", where, resolved, image.error().message));
    }

    std::vector<SpriteRegion> regions;
    if (entry["grid"].exists()) {
        TESERRA_TRY_ASSIGN(const SheetGrid grid, readGrid(entry["grid"], *name));
        Result<std::vector<SpriteRegion>> cells = gridRegions({image->width, image->height}, grid.grid);
        if (!cells) {
            return invalidSheet(std::format("{}grid: {}", where, cells.error().message));
        }
        regions = std::move(*cells);
        for (SpriteRegion& region : regions) {
            region.border = grid.border;
        }
    } else {
        TESERRA_TRY_ASSIGN(const auto border, readBorder(entry, where));
        regions.push_back({.name = std::string(*name),
                           .position = {0U, 0U},
                           .size = {image->width, image->height},
                           .border = border});
    }
    for (SpriteRegion& region : regions) {
        if (std::ranges::find(sources.regions, region.name, &SpriteRegion::name) != sources.regions.end()) {
            return invalidSheet(std::format("{}a second region named '{}'", where, region.name));
        }
        sources.images.push_back(assets::cropImage(*image, region.position, region.size));
        sources.regions.push_back(std::move(region));
    }
    return {};
}

// A sheet that needs only its texture: all of a load that the loading thread can do (prepare()).
struct PackedSheet {
    assets::ImageData image;
    std::string texturePath;
    std::vector<SpriteRegion> regions;
    f32 pixelsPerUnit = kDefaultPixelsPerUnit;
    std::vector<SheetClip> clips;
};

// `sources` packed into one image by `settings`, for the sheet at `path`. The texture is named after its
// texels, so a reload that packs other texels makes a new texture while sprites made before keep the old one,
// and one that packs the same texels shares it.
Result<PackedSheet> packSheet(std::string_view path, AtlasSources sources,
                              const assets::AtlasSettings& settings, f32 pixelsPerUnit,
                              std::vector<SheetClip> clips) {
    TESERRA_TRY_ASSIGN(assets::PackedAtlas packed, assets::packAtlas(sources.images, settings));
    for (usize i = 0; i < sources.regions.size(); ++i) {
        sources.regions[i].position = packed.positions[i];
    }
    const auto texels = std::string_view(reinterpret_cast<const char*>(packed.image.pixels.data()),
                                         packed.image.pixels.size());
    std::string texturePath =
        std::format("{}#atlas-{:016x}", path, std::hash<std::string_view>{}(texels) ^ packed.image.width);
    return PackedSheet{.image = std::move(packed.image),
                       .texturePath = std::move(texturePath),
                       .regions = std::move(sources.regions),
                       .pixelsPerUnit = pixelsPerUnit,
                       .clips = std::move(clips)};
}

// The sheet of `packed`, its texture made on `device`.
Result<SpriteSheet> makeSheet(assets::AssetLoadContext& context, rhi::Device& device, PackedSheet& packed) {
    assets::Asset<Texture> texture = context.load<Texture>(packed.texturePath, [&]() -> Result<Texture> {
        return Texture::fromImage(device, packed.image, context.settings(), packed.texturePath);
    });
    if (!texture.isLoaded()) {
        return fail(ErrorCode::DeviceFailure, Module::Renderer, "Cannot create the texture of the atlas");
    }
    return SpriteSheet(std::move(texture), std::move(packed.regions), packed.pixelsPerUnit,
                       std::move(packed.clips));
}

// Reads and packs the atlas file `bytes`, with the images it names.
template <typename Context>
Result<PackedSheet> packAtlasFile(const Context& context, std::span<const std::byte> bytes) {
    Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes);
    if (!document) {
        return Unexpected(Error{
            .code = document.error().code, .module = Module::Renderer, .message = document.error().message});
    }
    const assets::JsonValue root = document->root();
    if (!root.isObject()) {
        return invalidSheet(std::format("An atlas file holds an object, not {}", root.typeName()));
    }
    const assets::JsonValue images = root["images"];
    if (!images.isArray() || images.size() == 0) {
        return invalidSheet("'images' must be an array of at least one image");
    }
    TESERRA_TRY_ASSIGN(const f32 pixelsPerUnit, readPixelsPerUnit(root));
    constexpr u32 kLargestBorder = 64;
    constexpr u32 kLargestAtlas = 16384;
    TESERRA_TRY_ASSIGN(const u32 padding, readAtlasCount(root, "padding", 1, kLargestBorder));
    TESERRA_TRY_ASSIGN(const u32 extrude, readAtlasCount(root, "extrude", 0, kLargestBorder));
    TESERRA_TRY_ASSIGN(const u32 maxSize, readAtlasCount(root, "maxSize", 4096, kLargestAtlas));

    AtlasSources sources;
    Result<void> result;
    usize index = 0;
    images.forEach([&](assets::JsonValue entry) {
        result = addAtlasImage(context, entry, index++, sources);
        return result.has_value();
    });
    TESERRA_TRY(result);

    return packSheet(context.path(), std::move(sources),
                     {.padding = padding, .extrude = extrude, .maxSize = maxSize}, pixelsPerUnit, {});
}

// Reads and packs the Aseprite file `bytes` at `path`.
Result<PackedSheet> packAsepriteFile(std::string_view path, std::span<const std::byte> bytes) {
    Result<assets::AsepriteFile> file = assets::readAseprite(bytes);
    if (!file) {
        return Unexpected(
            Error{.code = file.error().code, .module = Module::Renderer, .message = file.error().message});
    }
    const std::string_view stem = stemOf(path);
    AtlasSources sources;
    std::vector<f32> durations;
    for (usize index = 0; index < file->frames.size(); ++index) {
        assets::AsepriteFrame& frame = file->frames[index];
        sources.regions.push_back({.name = std::format("{}{}", stem, index),
                                   .position = {0U, 0U},
                                   .size = {frame.image.width, frame.image.height}});
        sources.images.push_back(std::move(frame.image));
        durations.push_back(static_cast<f32>(frame.durationMs) / 1000.0F);
    }
    // A slice is cut from its frame, where it lies on the canvas.
    for (const assets::AsepriteSlice& slice : file->slices) {
        const IVec2 canvas{file->size};
        const IVec2 end = slice.position + IVec2{slice.size};
        const IVec2 low{std::clamp(slice.position.x, 0, canvas.x), std::clamp(slice.position.y, 0, canvas.y)};
        const IVec2 high{std::clamp(end.x, 0, canvas.x), std::clamp(end.y, 0, canvas.y)};
        if (slice.frame >= sources.images.size() || high.x <= low.x || high.y <= low.y ||
            std::ranges::find(sources.regions, slice.name, &SpriteRegion::name) != sources.regions.end()) {
            continue;
        }
        const UVec2 size{high - low};
        sources.images.push_back(assets::cropImage(sources.images[slice.frame], UVec2{low}, size));
        sources.regions.push_back(
            {.name = slice.name, .position = {0U, 0U}, .size = size, .border = slice.border});
    }
    std::vector<SheetClip> clips;
    clips.reserve(file->tags.size());
    for (const assets::AsepriteTag& tag : file->tags) {
        clips.push_back(clipOfTag(tag, durations));
    }
    return packSheet(path, std::move(sources), {.padding = 1, .extrude = 0, .maxSize = 8192},
                     kDefaultPixelsPerUnit, std::move(clips));
}

// What the loading thread packed, or else `pack()` now.
template <typename Pack>
Result<SpriteSheet> loadPacked(assets::AssetLoadContext& context, rhi::Device& device, const Pack& pack) {
    if (PackedSheet* const packed = context.prepared<PackedSheet>()) {
        return makeSheet(context, device, *packed);
    }
    TESERRA_TRY_ASSIGN(PackedSheet packed, pack());
    return makeSheet(context, device, packed);
}

} // namespace

Result<assets::PreparedAsset> AtlasLoader::prepare(const assets::AssetPrepareContext& context,
                                                   std::span<const std::byte> bytes) const {
    TESERRA_TRY_ASSIGN(PackedSheet packed, packAtlasFile(context, bytes));
    return assets::PreparedAsset::make(std::move(packed));
}

Result<SpriteSheet> AtlasLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    return loadPacked(context, *m_device, [&] { return packAtlasFile(context, bytes); });
}

Result<void> AtlasLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                 SpriteSheet& asset) {
    TESERRA_TRY_ASSIGN(SpriteSheet next, load(context, bytes));
    asset = std::move(next);
    return {};
}

Result<assets::PreparedAsset> AsepriteLoader::prepare(const assets::AssetPrepareContext& context,
                                                      std::span<const std::byte> bytes) const {
    TESERRA_TRY_ASSIGN(PackedSheet packed, packAsepriteFile(context.path(), bytes));
    return assets::PreparedAsset::make(std::move(packed));
}

Result<SpriteSheet> AsepriteLoader::load(assets::AssetLoadContext& context,
                                         std::span<const std::byte> bytes) {
    return loadPacked(context, *m_device, [&] { return packAsepriteFile(context.path(), bytes); });
}

Result<void> AsepriteLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                    SpriteSheet& asset) {
    TESERRA_TRY_ASSIGN(SpriteSheet next, load(context, bytes));
    asset = std::move(next);
    return {};
}

} // namespace teserra::renderer
