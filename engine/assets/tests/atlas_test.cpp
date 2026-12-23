// Texture atlases (ADR-0049): layouts that hold every image without overlaps in the smallest power-of-two
// size, the same layout for the same input, padding and extruded edges, and the errors.

#include <teserra/assets/atlas.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

// An image of `width` x `height` texels whose texel (x, y) is {x, y, id, 255}.
ImageData labeled(u32 width, u32 height, u8 id) {
    ImageData image{.width = width, .height = height, .format = ImageFormat::Rgba8};
    image.pixels.resize(image.rowPitch() * height);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            std::byte* const texel = image.pixels.data() + (usize{y} * image.rowPitch()) + (usize{x} * 4);
            texel[0] = static_cast<std::byte>(x);
            texel[1] = static_cast<std::byte>(y);
            texel[2] = static_cast<std::byte>(id);
            texel[3] = std::byte{255};
        }
    }
    return image;
}

std::array<u8, 4> texelAt(const ImageData& image, u32 x, u32 y) {
    const std::byte* const texel = image.pixels.data() + (usize{y} * image.rowPitch()) + (usize{x} * 4);
    return {static_cast<u8>(texel[0]), static_cast<u8>(texel[1]), static_cast<u8>(texel[2]),
            static_cast<u8>(texel[3])};
}

// Whether the rectangles of `sizes` at `positions`, grown by `margin` on each side, overlap or leave `atlas`.
bool overlapsOrLeaves(const std::vector<UVec2>& sizes, const std::vector<UVec2>& positions, UVec2 atlas,
                      u32 margin) {
    for (usize i = 0; i < sizes.size(); ++i) {
        if (positions[i].x < margin || positions[i].y < margin ||
            positions[i].x + sizes[i].x + margin > atlas.x ||
            positions[i].y + sizes[i].y + margin > atlas.y) {
            return true;
        }
        for (usize j = i + 1; j < sizes.size(); ++j) {
            const bool apartX = positions[i].x + sizes[i].x + (2 * margin) <= positions[j].x ||
                                positions[j].x + sizes[j].x + (2 * margin) <= positions[i].x;
            const bool apartY = positions[i].y + sizes[i].y + (2 * margin) <= positions[j].y ||
                                positions[j].y + sizes[j].y + (2 * margin) <= positions[i].y;
            if (!apartX && !apartY) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_CASE("Atlas: four equal squares fill the smallest atlas that holds them", "[assets][atlas]") {
    const std::vector<UVec2> sizes(4, UVec2{16, 16});

    const Result<AtlasLayout> layout = layoutAtlas(sizes, {.padding = 0});

    REQUIRE(layout.has_value());
    CHECK(layout->size == UVec2{32, 32});
    CHECK_FALSE(overlapsOrLeaves(sizes, layout->positions, layout->size, 0));
}

TEST_CASE("Atlas: 200 small images of mixed sizes go in without overlaps, the same way each time",
          "[assets][atlas]") {
    std::vector<UVec2> sizes;
    sizes.reserve(200);
    for (u32 i = 0; i < 200; ++i) {
        sizes.emplace_back(8 + ((i * 7) % 25), 8 + ((i * 13) % 19));
    }
    const AtlasSettings settings{.padding = 2, .extrude = 1, .maxSize = 2048};

    const Result<AtlasLayout> layout = layoutAtlas(sizes, settings);

    REQUIRE(layout.has_value());
    CHECK(layout->positions.size() == sizes.size());
    CHECK(layout->size.x <= 512);
    CHECK(layout->size.y <= 512);
    // Each image keeps its extruded edge, and two neighbors' edges keep the padding between them.
    CHECK_FALSE(overlapsOrLeaves(sizes, layout->positions, layout->size, 1));
    for (usize i = 0; i < sizes.size(); ++i) {
        for (usize j = i + 1; j < sizes.size(); ++j) {
            const UVec2 a = layout->positions[i];
            const UVec2 b = layout->positions[j];
            const bool apartX = a.x + sizes[i].x + 1 + 2 + 1 <= b.x || b.x + sizes[j].x + 1 + 2 + 1 <= a.x;
            const bool apartY = a.y + sizes[i].y + 1 + 2 + 1 <= b.y || b.y + sizes[j].y + 1 + 2 + 1 <= a.y;
            REQUIRE((apartX || apartY));
        }
    }
    const Result<AtlasLayout> again = layoutAtlas(sizes, settings);
    REQUIRE(again.has_value());
    CHECK(again->size == layout->size);
    CHECK(again->positions == layout->positions);
}

TEST_CASE("Atlas: a wide image makes a wide atlas, not a square one", "[assets][atlas]") {
    const std::vector<UVec2> sizes{{100, 10}, {20, 10}};

    const Result<AtlasLayout> layout = layoutAtlas(sizes, {.padding = 0});

    REQUIRE(layout.has_value());
    CHECK(layout->size == UVec2{128, 16});
}

TEST_CASE("Atlas: the padding past the last images takes no room", "[assets][atlas]") {
    const Result<AtlasLayout> single = layoutAtlas(std::vector{UVec2{16, 16}}, {.padding = 1});
    REQUIRE(single.has_value());
    CHECK(single->size == UVec2{16, 16});

    // As large as an atlas may be.
    const Result<AtlasLayout> largest =
        layoutAtlas(std::vector{UVec2{64, 64}}, {.padding = 1, .maxSize = 64});
    REQUIRE(largest.has_value());
    CHECK(largest->size == UVec2{64, 64});
}

TEST_CASE("Atlas: a packed image copies each image and repeats its edges into the extruded border",
          "[assets][atlas]") {
    const std::vector<ImageData> images{labeled(3, 2, 1), labeled(2, 2, 2)};

    const Result<PackedAtlas> atlas = packAtlas(images, {.padding = 1, .extrude = 1});

    REQUIRE(atlas.has_value());
    CHECK(atlas->image.pixels.size() == atlas->image.rowPitch() * atlas->image.height);
    for (usize i = 0; i < images.size(); ++i) {
        const UVec2 at = atlas->positions[i];
        const auto id = static_cast<u8>(i + 1);
        for (u32 y = 0; y < images[i].height; ++y) {
            for (u32 x = 0; x < images[i].width; ++x) {
                CHECK(texelAt(atlas->image, at.x + x, at.y + y) ==
                      std::array<u8, 4>{static_cast<u8>(x), static_cast<u8>(y), id, 255});
            }
        }
        const u32 right = at.x + images[i].width - 1;
        const u32 bottom = at.y + images[i].height - 1;
        CHECK(texelAt(atlas->image, at.x - 1, at.y - 1) == std::array<u8, 4>{0, 0, id, 255}); // the corner
        CHECK(texelAt(atlas->image, right + 1, at.y) == texelAt(atlas->image, right, at.y));
        CHECK(texelAt(atlas->image, at.x, bottom + 1) == texelAt(atlas->image, at.x, bottom));
    }
}

TEST_CASE("Atlas: wrong input fails with what was wrong", "[assets][atlas]") {
    const std::vector<UVec2> none;
    CHECK(layoutAtlas(none, {}).error().code == ErrorCode::InvalidArgument);
    const std::vector<UVec2> empty{{4, 4}, {0, 4}};
    CHECK_THAT(layoutAtlas(empty, {}).error().message, ContainsSubstring("image 1 is empty"));
    const std::vector<UVec2> large{{65, 8}};
    CHECK(layoutAtlas(large, {.padding = 0, .maxSize = 64}).error().code == ErrorCode::Unsupported);
    const std::vector<UVec2> many(5, UVec2{32, 32});
    const Result<AtlasLayout> full = layoutAtlas(many, {.padding = 0, .maxSize = 64});
    REQUIRE_FALSE(full.has_value());
    CHECK_THAT(full.error().message, ContainsSubstring("5 images do not fit in a 64x64 atlas"));

    ImageData broken = labeled(2, 2, 1);
    broken.pixels.pop_back();
    const std::vector<ImageData> images{broken};
    CHECK(packAtlas(images, {}).error().code == ErrorCode::InvalidArgument);
}
