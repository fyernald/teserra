// The splitter's rules (#441): when it joins and where its pieces land.

#include "split.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: splitters join the crowd late, and a demo meets them early",
          "[lantern_rush][split]") {
    CHECK_FALSE(splitterJoins(3.4F, balance::kSplittersFromHeat, 0.0F));
    CHECK(splitterJoins(3.5F, balance::kSplittersFromHeat, 0.0F));
    CHECK(splitterJoins(9.0F, balance::kSplittersFromHeat, balance::kSplitterShare - 0.01F));
    CHECK_FALSE(splitterJoins(9.0F, balance::kSplittersFromHeat, balance::kSplitterShare));
    CHECK(balance::kDemoSplittersFromHeat < balance::kSplittersFromHeat);
}

TEST_CASE("Lantern Rush: the pieces of a splitter land evenly round a ring", "[lantern_rush][split]") {
    for (teserra::u32 index = 0; index < balance::kSplitPieces; ++index) {
        const SplitStep step = splitStep(index, balance::kSplitPieces, 0.0F);
        CHECK(std::sqrt((step.x * step.x) + (step.y * step.y)) == Approx(balance::kSplitScatter));
    }
    // The first piece, unturned, lies straight to the right.
    const SplitStep first = splitStep(0, balance::kSplitPieces, 0.0F);
    CHECK(first.x == Approx(balance::kSplitScatter));
    CHECK(first.y == Approx(0.0F).margin(1e-5));
    // Turning the ring by a whole turn changes nothing.
    const SplitStep turned = splitStep(1, balance::kSplitPieces, 1.0F);
    const SplitStep plain = splitStep(1, balance::kSplitPieces, 0.0F);
    CHECK(turned.x == Approx(plain.x).margin(1e-4));
    CHECK(turned.y == Approx(plain.y).margin(1e-4));
}

TEST_CASE("Lantern Rush: the pieces of a splitter are weaker than the splitter", "[lantern_rush][split]") {
    CHECK(balance::kSplitPieces >= 2);
    CHECK(balance::kSplitToughness <= 1.0F);
}
