// The rune sites (#494): where a stone may stand, and what it offers.

#include "runes.hpp"

#include "offer.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string_view>

using namespace lantern;

namespace {

// '#' stands; the start is the lower left corner (row 0 is the first string).
constexpr std::array<std::string_view, 5> kMap{
    ".....#...", //
    ".....#...", //
    ".....#.#.", //
    ".....#.#.", //
    ".....#...",
};

} // namespace

TEST_CASE("Lantern Rush: only what can be walked to counts, and a stone wants room",
          "[lantern_rush][runes]") {
    const auto blocked = [](int x, int y) {
        return kMap[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '#';
    };
    const std::vector<bool> reached = reachableCells(9, 5, 0, 0, blocked);
    CHECK(reached[0]);
    CHECK(reached[4]);
    CHECK_FALSE(reached[5]); // the wall
    CHECK_FALSE(reached[6]); // behind it
    CHECK(roomForRune(reached, 9, 5, 2, 2));
    CHECK_FALSE(roomForRune(reached, 9, 5, 4, 2)); // against the wall
    CHECK_FALSE(roomForRune(reached, 9, 5, 7, 1)); // cut off
    CHECK_FALSE(roomForRune(reached, 9, 5, 0, 2)); // the map's edge
}

TEST_CASE("Lantern Rush: a rune offers only cards held, each once", "[lantern_rush][runes]") {
    std::array<teserra::u32, kUpgradeCount> levels{};
    float next = 0.0F;
    const auto random = [&next] {
        next += 0.37F;
        next -= next >= 1.0F ? 1.0F : 0.0F;
        return next;
    };
    CHECK(raisableCards(levels) == 0);
    CHECK(drawOwned(levels, random).count == 0);
    levels[2] = 1;
    const Offer one = drawOwned(levels, random);
    REQUIRE(one.count == 1);
    CHECK(one.choices[0] == static_cast<Upgrade>(2));
    levels[0] = 3;
    levels[5] = 1;
    levels[7] = 2;
    CHECK(raisableCards(levels) == 4);
    for (int draw = 0; draw < 50; ++draw) {
        const Offer offer = drawOwned(levels, random);
        REQUIRE(offer.count == kOfferSize);
        for (teserra::u32 i = 0; i < offer.count; ++i) {
            CHECK(levels[static_cast<std::size_t>(offer.choices[i])] > 0);
            for (teserra::u32 j = 0; j < i; ++j) {
                CHECK(offer.choices[i] != offer.choices[j]);
            }
        }
    }
}

TEST_CASE("Lantern Rush: a rune leaves a card at its last level alone", "[lantern_rush][runes]") {
    std::array<teserra::u32, kUpgradeCount> levels{};
    const auto random = [] { return 0.5F; };
    levels[static_cast<std::size_t>(Upgrade::Pulse)] = kShockwaveLevels;
    CHECK(raisableCards(levels) == 0);
    CHECK(drawOwned(levels, random).count == 0);
    levels[static_cast<std::size_t>(Upgrade::Ghost)] = kGhostLevels - 1;
    CHECK(raisableCards(levels) == 1);
    const Offer offer = drawOwned(levels, random);
    REQUIRE(offer.count == 1);
    CHECK(offer.choices[0] == Upgrade::Ghost);
}
