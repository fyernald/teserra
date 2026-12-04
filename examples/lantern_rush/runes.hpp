#pragma once

// The rune sites (#494): stones about the island that raise a card already held, for waiting by one. Here the
// numbers and where a stone may stand, tested on their own (runes_test.cpp); runes.cpp places and draws them.

#include <teserra/core/types.hpp>

#include <vector>

namespace lantern {

namespace balance {

inline constexpr teserra::u32 kRunes = 3;
/// How near the bearer waits, how long, and how long a used stone stays dark before it lights elsewhere.
inline constexpr teserra::f32 kRuneRadius = 1.5F;
inline constexpr teserra::f32 kRuneSeconds = 4.0F;
inline constexpr teserra::f32 kRuneRestSeconds = 90.0F;
/// A stone lights this far from the bearer and from the other stones.
inline constexpr teserra::f32 kRuneNear = 7.0F;
inline constexpr teserra::f32 kRuneFar = 30.0F;
inline constexpr teserra::f32 kRuneApart = 10.0F;

} // namespace balance

/// Which cells of a width x height grid can be walked to from (x, y), four ways, where `blocked(x, y)` says
/// what stands. One flag a cell, row by row.
template <typename Blocked>
[[nodiscard]] std::vector<bool> reachableCells(int width, int height, int x, int y, Blocked&& blocked) {
    std::vector<bool> reached(static_cast<teserra::usize>(width) * static_cast<teserra::usize>(height),
                              false);
    std::vector<int> open;
    const auto visit = [&](int column, int row) {
        if (column < 0 || row < 0 || column >= width || row >= height) {
            return;
        }
        const int cell = (row * width) + column;
        if (!reached[static_cast<teserra::usize>(cell)] && !blocked(column, row)) {
            reached[static_cast<teserra::usize>(cell)] = true;
            open.push_back(cell);
        }
    };
    visit(x, y);
    while (!open.empty()) {
        const int cell = open.back();
        open.pop_back();
        visit((cell % width) - 1, cell / width);
        visit((cell % width) + 1, cell / width);
        visit(cell % width, (cell / width) - 1);
        visit(cell % width, (cell / width) + 1);
    }
    return reached;
}

/// Whether a stone may stand on cell (x, y): it and the eight around it can be walked to.
[[nodiscard]] inline bool roomForRune(const std::vector<bool>& reached, int width, int height, int x, int y) {
    if (x < 1 || y < 1 || x >= width - 1 || y >= height - 1) {
        return false;
    }
    for (int row = y - 1; row <= y + 1; ++row) {
        for (int column = x - 1; column <= x + 1; ++column) {
            const teserra::usize cell =
                (static_cast<teserra::usize>(row) * static_cast<teserra::usize>(width)) +
                static_cast<teserra::usize>(column);
            if (!reached[cell]) {
                return false;
            }
        }
    }
    return true;
}

} // namespace lantern
