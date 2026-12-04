#pragma once

// The map (#495): which part of the island it shows, how its picture is painted and where a thing of the
// world lands on it. Plain functions, tested on their own (mapview_test.cpp); mapview.cpp draws it. World
// cells count from the lower left, one a unit.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace lantern {

/// What a cell of the island is on the map.
enum class Ground : teserra::u8 {
    Water,
    Rock,
    Sand,
    Grass
};

/// A box of cells: its lower-left one and its size.
struct Span {
    int left = 0;
    int bottom = 0;
    int width = 0;
    int height = 0;
};

/// The box of all that is not water on a width x height grid, grown by `margin` and kept inside it; the whole
/// grid if there is only water. `at(x, y)` is the cell's Ground.
template <typename At>
[[nodiscard]] Span landSpan(int width, int height, At&& at, int margin) {
    int left = width;
    int bottom = height;
    int right = -1;
    int top = -1;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (at(x, y) != Ground::Water) {
                left = std::min(left, x);
                right = std::max(right, x);
                bottom = std::min(bottom, y);
                top = std::max(top, y);
            }
        }
    }
    if (right < 0) {
        return {.left = 0, .bottom = 0, .width = width, .height = height};
    }
    left = std::max(0, left - margin);
    bottom = std::max(0, bottom - margin);
    right = std::min(width - 1, right + margin);
    top = std::min(height - 1, top + margin);
    return {.left = left, .bottom = bottom, .width = right - left + 1, .height = top - bottom + 1};
}

/// The color of a cell on the map: red, green, blue, in sRGB.
[[nodiscard]] constexpr std::array<teserra::u8, 3> groundColor(Ground ground) {
    switch (ground) {
        case Ground::Water:
            return {38, 72, 104};
        case Ground::Rock:
            return {86, 84, 92};
        case Ground::Sand:
            return {196, 170, 112};
        case Ground::Grass:
            return {118, 150, 74};
    }
    return {0, 0, 0};
}

/// The map's picture: one texel a cell of `span`, RGBA, the top row first.
template <typename At>
[[nodiscard]] std::vector<std::byte> paintMap(Span span, At&& at) {
    std::vector<std::byte> texels;
    texels.reserve(static_cast<teserra::usize>(span.width) * static_cast<teserra::usize>(span.height) * 4);
    for (int row = span.height - 1; row >= 0; --row) {
        for (int column = 0; column < span.width; ++column) {
            for (const teserra::u8 channel : groundColor(at(span.left + column, span.bottom + row))) {
                texels.push_back(static_cast<std::byte>(channel));
            }
            texels.push_back(std::byte{255});
        }
    }
    return texels;
}

/// Where a world point lands on the map of `span`, 0 to 1 from its lower left; outside, on its edge.
[[nodiscard]] inline teserra::Vec2 mapShare(teserra::Vec2 world, Span span) {
    return {
        std::clamp((world.x - static_cast<teserra::f32>(span.left)) / static_cast<teserra::f32>(span.width),
                   0.0F, 1.0F),
        std::clamp((world.y - static_cast<teserra::f32>(span.bottom)) /
                       static_cast<teserra::f32>(span.height),
                   0.0F, 1.0F)};
}

} // namespace lantern
