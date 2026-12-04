// The island's items (#464): their odds and how long they last.

#include "items.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <string>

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

TEST_CASE("Lantern Rush: the item cards say what the rules do", "[lantern_rush][items]") {
    const auto says = [](Item item, float share) {
        const std::string percent = std::to_string(static_cast<int>(std::lround(share * 100.0F))) + "%";
        return kItems[static_cast<std::size_t>(item)].detail.find(percent) != std::string_view::npos;
    };
    CHECK(says(Item::Meat, balance::kMeatHeals));
    CHECK(says(Item::Bracelet, balance::kBraceletDamage - 1.0F));
    CHECK(says(Item::Boots, balance::kBootsSpeed - 1.0F));
}

TEST_CASE("Lantern Rush: a chest offers different items", "[lantern_rush][items]") {
    for (int draw = 0; draw < 1000; ++draw) {
        int step = draw;
        const auto drawn = drawItems([&step] {
            step = (step * 7919 + 13) % 1000;
            return static_cast<float>(step) / 1000.0F;
        });
        CHECK(drawn[0] != drawn[1]);
        CHECK(drawn[0] != drawn[2]);
        CHECK(drawn[1] != drawn[2]);
    }
    // Even at the roll's very top.
    const auto last = drawItems([] { return 0.999999F; });
    CHECK(last[0] != last[1]);
    CHECK(last[1] != last[2]);
}

TEST_CASE("Lantern Rush: clones are an EPIC find that only chests hold", "[lantern_rush][items]") {
    const ItemSpec& clone = kItems[static_cast<std::size_t>(Item::Clone)];
    CHECK(clone.rarity == Rarity::Epic);
    CHECK(clone.seconds == 15.0F);
    CHECK(clone.dropWeight == 0);
    CHECK(clone.chestWeight > 0);
    CHECK(balance::kCloneDamage < 1.0F);
    for (int i = 0; i < 10'000; ++i) {
        CHECK(pickItem(static_cast<float>(i) / 10'000.0F, &ItemSpec::dropWeight) != Item::Clone);
    }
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
