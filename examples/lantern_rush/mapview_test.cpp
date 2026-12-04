// The map (#495): the part of the island it shows, its picture and where things land on it.

#include "mapview.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string_view>

using namespace lantern;
using Catch::Approx;

namespace {

// Row 0 is the lowest, as the world counts. '~' water, 'r' rock, 's' sand, 'g' grass.
constexpr std::array<std::string_view, 5> kMap{
    "~~~~~~~~", //
    "~~~~~~~~", //
    "~~gg~~~~", //
    "~~srg~~~", //
    "~~~~~~~~",
};

Ground at(int x, int y) {
    switch (kMap[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)]) {
        case 'r':
            return Ground::Rock;
        case 's':
            return Ground::Sand;
        case 'g':
            return Ground::Grass;
        default:
            return Ground::Water;
    }
}

} // namespace

TEST_CASE("Lantern Rush: the map shows the land, with a margin of sea", "[lantern_rush][map]") {
    const Span tight = landSpan(8, 5, at, 0);
    CHECK(tight.left == 2);
    CHECK(tight.bottom == 2);
    CHECK(tight.width == 3);
    CHECK(tight.height == 2);
    const Span wide = landSpan(8, 5, at, 3);
    CHECK(wide.left == 0);
    CHECK(wide.bottom == 0);
    CHECK(wide.width == 8);
    CHECK(wide.height == 5);
    const Span sea = landSpan(4, 3, [](int, int) { return Ground::Water; }, 1);
    CHECK(sea.width == 4);
    CHECK(sea.height == 3);
}

TEST_CASE("Lantern Rush: the map is painted north up, one texel a cell", "[lantern_rush][map]") {
    const Span span = landSpan(8, 5, at, 0);
    const std::vector<std::byte> texels = paintMap(span, at);
    REQUIRE(texels.size() == std::size_t{3} * 2 * 4);
    const auto red = [&](std::size_t column, std::size_t row) {
        return std::to_integer<int>(texels[((row * 3) + column) * 4]);
    };
    // The top row of the picture is the northern row of the land: sand, rock, grass.
    CHECK(red(0, 0) == groundColor(Ground::Sand)[0]);
    CHECK(red(1, 0) == groundColor(Ground::Rock)[0]);
    CHECK(red(2, 0) == groundColor(Ground::Grass)[0]);
    CHECK(red(2, 1) == groundColor(Ground::Water)[0]);
}

TEST_CASE("Lantern Rush: a place in the world lands on the same place of the map", "[lantern_rush][map]") {
    const Span span{.left = 10, .bottom = 20, .width = 40, .height = 20};
    CHECK(mapShare({10.0F, 20.0F}, span).x == Approx(0.0F));
    CHECK(mapShare({30.0F, 35.0F}, span).x == Approx(0.5F));
    CHECK(mapShare({30.0F, 35.0F}, span).y == Approx(0.75F));
    CHECK(mapShare({999.0F, -5.0F}, span).x == Approx(1.0F));
    CHECK(mapShare({999.0F, -5.0F}, span).y == Approx(0.0F));
}
