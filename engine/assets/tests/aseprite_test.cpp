// Aseprite files: frames composed from their visible layers (opacity, z-index, hidden groups, cels off the
// canvas), RGBA, grayscale and indexed color, linked and compressed cels, tags, slices, and broken files.
//
// The files are written by test::writeAseprite(), so every field is chosen exactly.

#include <teserra/assets/aseprite.hpp>

#include <teserra/test/aseprite.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

// `count` RGBA pixels of one color.
std::vector<u8> solid(usize count, std::array<u8, 4> color) {
    std::vector<u8> pixels;
    pixels.reserve(count * 4);
    for (usize i = 0; i < count; ++i) {
        pixels.insert(pixels.end(), color.begin(), color.end());
    }
    return pixels;
}

std::array<u8, 4> pixelAt(const ImageData& image, u32 x, u32 y) {
    const std::byte* const pixel = image.pixels.data() + (usize{y} * image.rowPitch()) + (usize{x} * 4);
    return {static_cast<u8>(pixel[0]), static_cast<u8>(pixel[1]), static_cast<u8>(pixel[2]),
            static_cast<u8>(pixel[3])};
}

constexpr std::array<u8, 4> kRed{255, 0, 0, 255};
constexpr std::array<u8, 4> kBlue{0, 0, 255, 255};
constexpr std::array<u8, 4> kClear{0, 0, 0, 0};

} // namespace

TEST_CASE("Aseprite: frames compose their visible layers bottom to top, with their durations",
          "[assets][aseprite]") {
    test::AseDocument doc{.width = 4, .height = 2};
    doc.layers = {{.name = "back"}, {.name = "front"}, {.name = "hidden", .visible = false}};
    doc.frames.push_back(
        {.duration = 80,
         .cels = {{.layer = 0, .width = 4, .height = 2, .pixels = solid(8, kRed)},
                  {.layer = 1, .x = 2, .width = 2, .height = 2, .pixels = solid(4, kBlue)},
                  {.layer = 2, .width = 4, .height = 2, .pixels = solid(8, {0, 255, 0, 255})}}});
    doc.frames.push_back({.duration = 120,
                          .cels = {{.layer = 1,
                                    .x = -1,
                                    .y = 1,
                                    .width = 2,
                                    .height = 2,
                                    .pixels = solid(4, kBlue),
                                    .compressed = true}}});

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE(file.has_value());
    CHECK(file->size == UVec2{4, 2});
    REQUIRE(file->frames.size() == 2);
    const ImageData& first = file->frames[0].image;
    CHECK(file->frames[0].durationMs == 80);
    CHECK(first.width == 4);
    CHECK(pixelAt(first, 0, 0) == kRed);
    CHECK(pixelAt(first, 1, 1) == kRed);
    CHECK(pixelAt(first, 2, 0) == kBlue);
    CHECK(pixelAt(first, 3, 1) == kBlue);
    // The second frame's cel sticks out at the left and the bottom: only its top right pixel lands.
    const ImageData& second = file->frames[1].image;
    CHECK(file->frames[1].durationMs == 120);
    CHECK(pixelAt(second, 0, 1) == kBlue);
    CHECK(pixelAt(second, 0, 0) == kClear);
    CHECK(pixelAt(second, 1, 1) == kClear);
}

TEST_CASE("Aseprite: opacity of cels and layers mixes with what is below", "[assets][aseprite]") {
    test::AseDocument doc{.width = 1, .height = 1};
    doc.layers = {{.name = "back"}, {.name = "glass", .opacity = 128}};
    doc.frames.push_back({.cels = {{.layer = 0, .width = 1, .height = 1, .pixels = solid(1, kRed)},
                                   {.layer = 1, .width = 1, .height = 1, .pixels = solid(1, kBlue)}}});
    doc.frames.push_back(
        {.cels = {{.layer = 1, .width = 1, .height = 1, .pixels = solid(1, kBlue), .opacity = 128}}});

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE(file.has_value());
    const std::array<u8, 4> mixed = pixelAt(file->frames[0].image, 0, 0);
    CHECK(mixed[0] == 127);
    CHECK(mixed[2] == 128);
    CHECK(mixed[3] == 255);
    // Half of the layer's half: a quarter of the blue over nothing.
    const std::array<u8, 4> faint = pixelAt(file->frames[1].image, 0, 0);
    CHECK(faint[2] == 255);
    CHECK(faint[3] == 64);
}

TEST_CASE("Aseprite: a layer in a hidden group is hidden, and a z-index draws a cel above its neighbor",
          "[assets][aseprite]") {
    test::AseDocument doc{.width = 1, .height = 1};
    doc.layers = {{.name = "group", .visible = false, .group = true},
                  {.name = "inside", .childLevel = 1},
                  {.name = "lower"},
                  {.name = "upper"}};
    doc.frames.push_back(
        {.cels = {{.layer = 1, .width = 1, .height = 1, .pixels = solid(1, {0, 255, 0, 255})},
                  {.layer = 2, .width = 1, .height = 1, .pixels = solid(1, kRed), .zIndex = 2},
                  {.layer = 3, .width = 1, .height = 1, .pixels = solid(1, kBlue)}}});

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE(file.has_value());
    CHECK(pixelAt(file->frames[0].image, 0, 0) == kRed);
}

TEST_CASE("Aseprite: grayscale and indexed pixels become RGBA", "[assets][aseprite]") {
    test::AseDocument gray{.width = 2, .height = 1, .depth = 16};
    gray.layers = {{.name = "layer"}};
    gray.frames.push_back({.cels = {{.layer = 0, .width = 2, .height = 1, .pixels = {200, 255, 50, 0}}}});
    const Result<AsepriteFile> grayFile = readAseprite(test::writeAseprite(gray));
    REQUIRE(grayFile.has_value());
    CHECK(pixelAt(grayFile->frames[0].image, 0, 0) == std::array<u8, 4>{200, 200, 200, 255});
    CHECK(pixelAt(grayFile->frames[0].image, 1, 0) == kClear);

    test::AseDocument indexed{.width = 2, .height = 1, .depth = 8, .transparentIndex = 0};
    indexed.palette = {{9, 9, 9, 255}, {255, 0, 0, 255}, {0, 0, 255, 255}};
    indexed.layers = {{.name = "background", .background = true}, {.name = "layer"}};
    indexed.frames.push_back({.cels = {{.layer = 0, .width = 2, .height = 1, .pixels = {2, 2}},
                                       {.layer = 1, .width = 2, .height = 1, .pixels = {1, 0}}}});
    const Result<AsepriteFile> indexedFile = readAseprite(test::writeAseprite(indexed));
    REQUIRE(indexedFile.has_value());
    CHECK(pixelAt(indexedFile->frames[0].image, 0, 0) == kRed);
    // Index 0 is transparent on the upper layer, so the background's blue shows.
    CHECK(pixelAt(indexedFile->frames[0].image, 1, 0) == kBlue);
}

TEST_CASE("Aseprite: an old palette chunk counts only without a new one", "[assets][aseprite]") {
    test::AseDocument doc{.width = 1, .height = 1, .depth = 8, .transparentIndex = 0};
    doc.layers = {{.name = "layer"}};
    doc.frames.push_back({.cels = {{.layer = 0, .width = 1, .height = 1, .pixels = {1}}}});
    doc.oldPalette = {{0, 0, 0}, {255, 0, 0}};

    const Result<AsepriteFile> old = readAseprite(test::writeAseprite(doc));
    REQUIRE(old.has_value());
    CHECK(pixelAt(old->frames[0].image, 0, 0) == kRed);

    // Files with both have the alpha only in the new one.
    doc.palette = {{0, 0, 0, 255}, {255, 0, 0, 128}};
    const Result<AsepriteFile> both = readAseprite(test::writeAseprite(doc));
    REQUIRE(both.has_value());
    CHECK(pixelAt(both->frames[0].image, 0, 0) == std::array<u8, 4>{255, 0, 0, 128});
}

TEST_CASE("Aseprite: a cel larger than the limit is refused before its memory is taken",
          "[assets][aseprite]") {
    const bool compressed = GENERATE(false, true);
    test::AseDocument doc{.width = 1, .height = 1};
    doc.layers = {{.name = "layer"}};
    doc.frames.push_back({.cels = {{.layer = 0, .width = 65535, .height = 65535, .compressed = compressed}}});

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE_FALSE(file.has_value());
    CHECK(file.error().code == ErrorCode::Unsupported);
}

TEST_CASE("Aseprite: a linked cel shows the cel of an earlier frame", "[assets][aseprite]") {
    test::AseDocument doc{.width = 2, .height = 1};
    doc.layers = {{.name = "layer"}};
    doc.frames.push_back({.cels = {{.layer = 0, .width = 1, .height = 1, .pixels = solid(1, kRed)}}});
    doc.frames.push_back({.cels = {{.layer = 0, .x = 1, .linkedFrame = 0}}});

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE(file.has_value());
    CHECK(pixelAt(file->frames[1].image, 1, 0) == kRed);
    CHECK(pixelAt(file->frames[1].image, 0, 0) == kClear);
}

TEST_CASE("Aseprite: tags and slices come along", "[assets][aseprite]") {
    test::AseDocument doc{.width = 16, .height = 16};
    doc.layers = {{.name = "layer"}};
    doc.frames.resize(4);
    doc.tags = {{.name = "walk", .from = 0, .to = 2, .direction = 2},
                {.name = "hit", .from = 3, .to = 3, .repeat = 1}};
    doc.slices = {
        {.name = "panel", .x = 2, .y = 3, .width = 10, .height = 8, .center = std::array<i32, 4>{3, 2, 4, 4}},
        {.name = "hand", .x = 0, .y = 0, .width = 4, .height = 4, .pivot = std::array<i32, 2>{1, 2}}};

    const Result<AsepriteFile> file = readAseprite(test::writeAseprite(doc));

    REQUIRE(file.has_value());
    REQUIRE(file->tags.size() == 2);
    CHECK(file->tags[0].name == "walk");
    CHECK(file->tags[0].to == 2);
    CHECK(file->tags[0].direction == AsepriteDirection::PingPong);
    CHECK(file->tags[1].repeat == 1);
    REQUIRE(file->slices.size() == 2);
    CHECK(file->slices[0].position == IVec2{2, 3});
    CHECK(file->slices[0].size == UVec2{10, 8});
    CHECK(file->slices[0].border == std::array<u32, 4>{3, 2, 3, 2});
    CHECK_FALSE(file->slices[0].pivot.has_value());
    CHECK(file->slices[1].pivot == IVec2{1, 2});
}

TEST_CASE("Aseprite: broken files fail with what is wrong", "[assets][aseprite]") {
    const std::vector<std::byte> empty(10);
    CHECK_THAT(readAseprite(empty).error().message, ContainsSubstring("Not an Aseprite file"));

    test::AseDocument doc{.width = 2, .height = 2};
    doc.layers = {{.name = "layer"}};
    doc.frames.push_back({.cels = {{.layer = 0, .width = 2, .height = 2, .pixels = solid(4, kRed)}}});
    std::vector<std::byte> cut = test::writeAseprite(doc);
    cut.resize(cut.size() - 3);
    CHECK(readAseprite(cut).error().code == ErrorCode::InvalidData);

    doc.depth = 24;
    CHECK(readAseprite(test::writeAseprite(doc)).error().code == ErrorCode::Unsupported);
    doc.depth = 32;
    CHECK(readAseprite(test::writeAseprite(doc), {.maxDimension = 1}).error().code == ErrorCode::Unsupported);

    doc.frames[0].cels[0].layer = 5;
    CHECK_THAT(readAseprite(test::writeAseprite(doc)).error().message, ContainsSubstring("names no layer"));
    doc.frames[0].cels[0].layer = 0;
    doc.tags = {{.name = "past", .from = 0, .to = 3}};
    CHECK_THAT(readAseprite(test::writeAseprite(doc)).error().message, ContainsSubstring("tag 0"));
}
