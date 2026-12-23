#include <teserra/assets/atlas.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>

namespace teserra::assets {

namespace {

// A rectangle of the atlas, in texels.
struct Rect {
    u32 x = 0;
    u32 y = 0;
    u32 width = 0;
    u32 height = 0;

    [[nodiscard]] u32 right() const noexcept { return x + width; }
    [[nodiscard]] u32 bottom() const noexcept { return y + height; }

    [[nodiscard]] bool contains(const Rect& other) const noexcept {
        return other.x >= x && other.y >= y && other.right() <= right() && other.bottom() <= bottom();
    }

    [[nodiscard]] bool overlaps(const Rect& other) const noexcept {
        return other.x < right() && x < other.right() && other.y < bottom() && y < other.bottom();
    }
};

// The free rectangles of a MaxRects bin: every maximal empty rectangle, so they overlap each other.
class MaxRectsBin {
public:
    explicit MaxRectsBin(UVec2 size) {
        m_free.push_back({.x = 0, .y = 0, .width = size.x, .height = size.y});
    }

    // Places a cell of `width` x `height` where the shorter leftover side is smallest (then the longer
    // one); std::nullopt if it fits nowhere.
    [[nodiscard]] std::optional<UVec2> insert(u32 width, u32 height) {
        const Rect* best = nullptr;
        u32 bestShort = std::numeric_limits<u32>::max();
        u32 bestLong = std::numeric_limits<u32>::max();
        for (const Rect& free : m_free) {
            if (width > free.width || height > free.height) {
                continue;
            }
            const u32 leftoverX = free.width - width;
            const u32 leftoverY = free.height - height;
            const u32 shortSide = std::min(leftoverX, leftoverY);
            const u32 longSide = std::max(leftoverX, leftoverY);
            if (shortSide < bestShort || (shortSide == bestShort && longSide < bestLong)) {
                best = &free;
                bestShort = shortSide;
                bestLong = longSide;
            }
        }
        if (best == nullptr) {
            return std::nullopt;
        }
        const Rect placed{.x = best->x, .y = best->y, .width = width, .height = height};
        split(placed);
        return UVec2{placed.x, placed.y};
    }

private:
    // Cuts `placed` out of every free rectangle it overlaps, keeping the maximal leftovers, then drops the
    // free rectangles another one contains.
    void split(const Rect& placed) {
        std::vector<Rect> next;
        next.reserve(m_free.size() + 4);
        for (const Rect& free : m_free) {
            if (!free.overlaps(placed)) {
                next.push_back(free);
                continue;
            }
            if (placed.x > free.x) {
                next.push_back({.x = free.x, .y = free.y, .width = placed.x - free.x, .height = free.height});
            }
            if (placed.right() < free.right()) {
                next.push_back({.x = placed.right(),
                                .y = free.y,
                                .width = free.right() - placed.right(),
                                .height = free.height});
            }
            if (placed.y > free.y) {
                next.push_back({.x = free.x, .y = free.y, .width = free.width, .height = placed.y - free.y});
            }
            if (placed.bottom() < free.bottom()) {
                next.push_back({.x = free.x,
                                .y = placed.bottom(),
                                .width = free.width,
                                .height = free.bottom() - placed.bottom()});
            }
        }
        m_free.clear();
        for (usize i = 0; i < next.size(); ++i) {
            bool contained = false;
            for (usize j = 0; j < next.size() && !contained; ++j) {
                // Of two equal rectangles, the later one goes.
                contained = i != j && next[j].contains(next[i]) && (!next[i].contains(next[j]) || j < i);
            }
            if (!contained) {
                m_free.push_back(next[i]);
            }
        }
    }

    std::vector<Rect> m_free;
};

// Every cell placed in a bin of `size`, in `order`; std::nullopt if one does not fit.
std::optional<std::vector<UVec2>> tryLayout(std::span<const UVec2> cells, std::span<const usize> order,
                                            UVec2 size) {
    MaxRectsBin bin(size);
    std::vector<UVec2> positions(cells.size());
    for (const usize index : order) {
        const std::optional<UVec2> position = bin.insert(cells[index].x, cells[index].y);
        if (!position) {
            return std::nullopt;
        }
        positions[index] = *position;
    }
    return positions;
}

} // namespace

Result<AtlasLayout> layoutAtlas(std::span<const UVec2> sizes, const AtlasSettings& settings) {
    if (sizes.empty() || settings.maxSize == 0) {
        return fail(ErrorCode::InvalidArgument, Module::Assets, "An atlas needs images and a maxSize");
    }
    // Each cell holds the image, its extruded edges and the padding to its right and bottom neighbors.
    const u64 border = (u64{settings.extrude} * 2) + settings.padding;
    std::vector<UVec2> cells;
    cells.reserve(sizes.size());
    u64 area = 0;
    u64 widest = 0;
    u64 tallest = 0;
    for (const UVec2 size : sizes) {
        if (size.x == 0 || size.y == 0) {
            return fail(ErrorCode::InvalidArgument, Module::Assets, "Atlas image {} is empty", cells.size());
        }
        const u64 width = size.x + border;
        const u64 height = size.y + border;
        if (width > settings.maxSize + u64{settings.padding} ||
            height > settings.maxSize + u64{settings.padding}) {
            return fail(ErrorCode::Unsupported, Module::Assets, "Atlas image {} ({}x{}) is larger than {}",
                        cells.size(), size.x, size.y, settings.maxSize);
        }
        cells.emplace_back(static_cast<u32>(width), static_cast<u32>(height));
        area += width * height;
        widest = std::max(widest, width);
        tallest = std::max(tallest, height);
    }

    // Largest first: by the longer side, then the area; equal cells keep their order.
    std::vector<usize> order(cells.size());
    std::iota(order.begin(), order.end(), usize{0});
    std::ranges::stable_sort(order, [&](usize a, usize b) {
        const u32 longA = std::max(cells[a].x, cells[a].y);
        const u32 longB = std::max(cells[b].x, cells[b].y);
        if (longA != longB) {
            return longA > longB;
        }
        return u64{cells[a].x} * cells[a].y > u64{cells[b].x} * cells[b].y;
    });

    // The bin is as large as the atlas plus the padding past its right and bottom edges, which the last
    // cells do not need. Sizes grow from the smallest square that could hold the area, the shorter side
    // first.
    const u64 maxSize = std::bit_floor(u64{settings.maxSize});
    const auto atLeast = [](u64 texels) { return std::bit_ceil(std::max<u64>(texels, 1)); };
    u64 width = atLeast(std::max<u64>(widest - settings.padding, 1));
    u64 height = atLeast(std::max<u64>(tallest - settings.padding, 1));
    while ((width + settings.padding) * (height + settings.padding) < area) {
        (width <= height ? width : height) *= 2;
    }
    while (width <= maxSize && height <= maxSize) {
        const UVec2 bin{static_cast<u32>(width + settings.padding),
                        static_cast<u32>(height + settings.padding)};
        if (std::optional<std::vector<UVec2>> placed = tryLayout(cells, order, bin)) {
            for (UVec2& position : *placed) {
                position += UVec2{settings.extrude};
            }
            return AtlasLayout{.size = {static_cast<u32>(width), static_cast<u32>(height)},
                               .positions = std::move(*placed)};
        }
        if (width == maxSize && height == maxSize) {
            break;
        }
        (width <= height && width < maxSize ? width : height) *= 2;
        width = std::min(width, maxSize);
        height = std::min(height, maxSize);
    }
    return fail(ErrorCode::Unsupported, Module::Assets, "{} images do not fit in a {}x{} atlas", sizes.size(),
                settings.maxSize, settings.maxSize);
}

Result<PackedAtlas> packAtlas(std::span<const ImageData> images, const AtlasSettings& settings) {
    std::vector<UVec2> sizes;
    sizes.reserve(images.size());
    for (const ImageData& image : images) {
        if (image.pixels.size() != image.rowPitch() * image.height) {
            return fail(ErrorCode::InvalidArgument, Module::Assets,
                        "Atlas image {} has {} bytes for {}x{} pixels", sizes.size(), image.pixels.size(),
                        image.width, image.height);
        }
        sizes.emplace_back(image.width, image.height);
    }
    TESERRA_TRY_ASSIGN(AtlasLayout layout, layoutAtlas(sizes, settings));

    constexpr usize kTexel = bytesPerPixel(ImageFormat::Rgba8);
    PackedAtlas packed{
        .image = {.width = layout.size.x, .height = layout.size.y, .format = ImageFormat::Rgba8},
        .positions = std::move(layout.positions)};
    packed.image.pixels.resize(packed.image.rowPitch() * packed.image.height);
    const usize atlasPitch = packed.image.rowPitch();
    const i64 extrude = settings.extrude;
    for (usize i = 0; i < images.size(); ++i) {
        const ImageData& image = images[i];
        const UVec2 at = packed.positions[i];
        // Every texel of the extruded cell takes the image's nearest texel: its own inside, its edge outside.
        for (i64 y = -extrude; y < static_cast<i64>(image.height) + extrude; ++y) {
            const auto sourceY = static_cast<usize>(std::clamp<i64>(y, 0, i64{image.height} - 1));
            std::byte* const row = packed.image.pixels.data() + (static_cast<usize>(at.y + y) * atlasPitch);
            const std::byte* const sourceRow = image.pixels.data() + (sourceY * image.rowPitch());
            std::memcpy(row + (usize{at.x} * kTexel), sourceRow, image.rowPitch());
            for (i64 x = 1; x <= extrude; ++x) {
                std::memcpy(row + ((usize{at.x} - static_cast<usize>(x)) * kTexel), sourceRow, kTexel);
                std::memcpy(row + ((usize{at.x} + image.width - 1 + static_cast<usize>(x)) * kTexel),
                            sourceRow + ((usize{image.width} - 1) * kTexel), kTexel);
            }
        }
    }
    return packed;
}

} // namespace teserra::assets
