// Colors as people write them: hex codes in sRGB read into linear colors and written back the same.

#include <teserra/core/color.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <optional>

using namespace teserra;
using Catch::Matchers::WithinAbs;

TEST_CASE("colorFromHex: sRGB codes become linear colors, alpha as it is", "[core][color]") {
    const std::optional<Color> white = colorFromHex("#ffffff");
    REQUIRE(white.has_value());
    CHECK(white.value_or(Color{}) == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    const std::optional<Color> grey = colorFromHex("808080");
    REQUIRE(grey.has_value());
    CHECK_THAT(grey.value_or(Color{}).r, WithinAbs(0.2158605, 1e-5)); // sRGB 128 is far darker in linear
    const std::optional<Color> clear = colorFromHex("#FF000080");
    REQUIRE(clear.has_value());
    CHECK(clear.value_or(Color{}).r == 1.0F);
    CHECK_THAT(clear.value_or(Color{}).a, WithinAbs(128.0 / 255.0, 1e-6));
    CHECK_FALSE(colorFromHex("#fff").has_value());
    CHECK_FALSE(colorFromHex("#gggggg").has_value());
    CHECK_FALSE(colorFromHex("").has_value());
}

TEST_CASE("hexFromColor: every 8-bit code comes back as it was written", "[core][color]") {
    for (u32 channel = 0; channel < 256; ++channel) {
        CHECK(srgbFromLinear(linearFromSrgb(channel)) == channel);
    }
    CHECK(hexFromColor(colorFromHex("#e8c170").value_or(Color{})) == "#e8c170");
    CHECK(hexFromColor(colorFromHex("#e8c17040").value_or(Color{}), true) == "#e8c17040");
    // A brighter than white component shows as white.
    CHECK(hexFromColor(Color{.r = 1.45F, .g = -1.0F, .b = 0.5F, .a = 1.0F}) ==
          "#ff00bc"); // linear 0.5 is sRGB 188
}
