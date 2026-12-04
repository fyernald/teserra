// The island's items (#464): their odds and how long they last.

#include "items.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: drops and chests hold items by their weights", "[lantern_rush][items]") {
    for (const auto weight : {&ItemSpec::dropWeight, &ItemSpec::chestWeight}) {
        std::array<int, kItemCount> found{};
        constexpr int kRolls = 100'000;
        for (int i = 0; i < kRolls; ++i) {
            const float roll = (static_cast<float>(i) + 0.5F) / static_cast<float>(kRolls);
            ++found[static_cast<std::size_t>(pickItem(roll, weight))];
        }
        float total = 0.0F;
        for (const ItemSpec& item : kItems) {
            total += static_cast<float>(item.*weight);
        }
        for (std::size_t i = 0; i < kItemCount; ++i) {
            CHECK(static_cast<float>(found[i]) / kRolls ==
                  Approx(static_cast<float>(kItems[i].*weight) / total).margin(0.001));
        }
    }
    // A magnet is a rare find on the ground.
    CHECK(kItems[static_cast<std::size_t>(Item::Magnet)].dropWeight <
          kItems[static_cast<std::size_t>(Item::Meat)].dropWeight);
}

TEST_CASE("Lantern Rush: a buff starts over when taken again and ends in its time", "[lantern_rush][items]") {
    Buffs buffs;
    buffs.take(Item::Boots);
    CHECK(buffs.active(Item::Boots));
    CHECK_FALSE(buffs.active(Item::Quiver));
    buffs.tick(10.0F);
    buffs.take(Item::Boots);
    CHECK(buffs.left[static_cast<std::size_t>(Item::Boots)] == 15.0F);
    buffs.tick(0.0F); // paused: nothing passes
    CHECK(buffs.left[static_cast<std::size_t>(Item::Boots)] == 15.0F);
    buffs.tick(15.0F);
    CHECK_FALSE(buffs.active(Item::Boots));
    // Meat acts at once and leaves nothing running.
    buffs.take(Item::Meat);
    CHECK_FALSE(buffs.active(Item::Meat));
}
