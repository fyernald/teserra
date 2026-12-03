// Lantern Rush's level-up draw (#445): three different open upgrades, tiers by the weights, falling back when
// a tier has nothing left.

#include "offer.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace lantern;
using teserra::f32;
using teserra::u32;
using teserra::usize;

namespace {

// xorshift32, like the game's.
struct Random {
    u32 seed = 0x2545F491U;
    f32 operator()() {
        seed ^= seed << 13U;
        seed ^= seed >> 17U;
        seed ^= seed << 5U;
        return static_cast<f32>(seed >> 8U) / static_cast<f32>(1U << 24U);
    }
};

Rarity rarityOf(Upgrade upgrade) {
    return kUpgrades[static_cast<usize>(upgrade)].rarity;
}

} // namespace

TEST_CASE("Level-up offer: three different upgrades, the first card's tier by the weights", "[offer]") {
    const std::array<u32, kUpgradeCount> levels{};
    Random random;
    std::array<u32, kRarityCount> first{};
    constexpr u32 kDraws = 100'000;
    u32 repeats = 0;
    u32 withEpic = 0;
    for (u32 draw = 0; draw < kDraws; ++draw) {
        const Offer offer = drawOffer(levels, random);
        REQUIRE(offer.count == 3);
        repeats +=
            static_cast<u32>(offer.choices[0] == offer.choices[1] || offer.choices[0] == offer.choices[2] ||
                             offer.choices[1] == offer.choices[2]);
        ++first[static_cast<usize>(rarityOf(offer.choices[0]))];
        withEpic += static_cast<u32>(offer.best() == Rarity::Epic);
    }
    CHECK(repeats == 0);
    CHECK(static_cast<f32>(first[0]) / kDraws == Catch::Approx(0.75F).margin(0.01));
    CHECK(static_cast<f32>(first[1]) / kDraws == Catch::Approx(0.20F).margin(0.01));
    CHECK(static_cast<f32>(first[2]) / kDraws == Catch::Approx(0.05F).margin(0.005));
    // About one level-up in seven shows an epic card.
    CHECK(static_cast<f32>(withEpic) / kDraws == Catch::Approx(0.14F).margin(0.02));
}

TEST_CASE("Level-up offer: maxed upgrades are left out, and empty tiers fall back", "[offer]") {
    std::array<u32, kUpgradeCount> levels{};
    // Every common upgrade maxed: the cards come from the rare and epic ones.
    for (usize i = 0; i < kUpgradeCount; ++i) {
        if (kUpgrades[i].rarity == Rarity::Common) {
            levels[i] = kUpgrades[i].maxLevel;
        }
    }
    Random random;
    for (u32 draw = 0; draw < 1000; ++draw) {
        const Offer offer = drawOffer(levels, random);
        REQUIRE(offer.count == 3);
        for (u32 i = 0; i < offer.count; ++i) {
            CHECK(rarityOf(offer.choices[i]) != Rarity::Common);
        }
    }
    // Only one upgrade left, then none.
    for (usize i = 0; i < kUpgradeCount; ++i) {
        levels[i] = kUpgrades[i].maxLevel;
    }
    levels[static_cast<usize>(Upgrade::Speed)] = 0;
    const Offer one = drawOffer(levels, random);
    REQUIRE(one.count == 1);
    CHECK(one.choices[0] == Upgrade::Speed);
    CHECK(one.best() == Rarity::Common);
    levels[static_cast<usize>(Upgrade::Speed)] = kUpgrades[static_cast<usize>(Upgrade::Speed)].maxLevel;
    CHECK(drawOffer(levels, random).count == 0);
}
