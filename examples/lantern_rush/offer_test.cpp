// Lantern Rush's level-up draw (#445): three different upgrades, tiers by the weights; none runs out (#463).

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
    Random random;
    std::array<u32, kRarityCount> first{};
    constexpr u32 kDraws = 100'000;
    u32 repeats = 0;
    u32 withEpic = 0;
    for (u32 draw = 0; draw < kDraws; ++draw) {
        const Offer offer = drawOffer(random);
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

TEST_CASE("Level-up offer: every upgrade stays in the pool", "[offer]") {
    Random random;
    std::array<u32, kUpgradeCount> offered{};
    for (u32 draw = 0; draw < 2000; ++draw) {
        const Offer offer = drawOffer(random);
        for (u32 i = 0; i < offer.count; ++i) {
            ++offered[static_cast<usize>(offer.choices[i])];
        }
    }
    for (const u32 times : offered) {
        CHECK(times > 50);
    }
}

TEST_CASE("Level-up offer: the card says what a level does", "[offer]") {
    CHECK(upgradeText(Upgrade::ExtraBolt, kMaxArrows - 1) == "Multishot: +1 arrow");
    CHECK(upgradeText(Upgrade::ExtraBolt, kMaxArrows) == "Multishot: +15% arrow damage");
    CHECK(upgradeText(Upgrade::Embers, kMaxEmbers + 1) == "Fire spirits: hotter flames");
    CHECK(upgradeText(Upgrade::Pierce, 50) == "Piercing arrows: pass one more goblin");
}

TEST_CASE("Level-up offer: a boss chest holds the rare ones far more often", "[offer]") {
    Random random;
    std::array<u32, kRarityCount> first{};
    constexpr u32 kDraws = 100'000;
    for (u32 draw = 0; draw < kDraws; ++draw) {
        ++first[static_cast<usize>(rarityOf(drawOffer(random, kBossWeights).choices[0]))];
    }
    CHECK(static_cast<f32>(first[0]) / kDraws == Catch::Approx(0.20F).margin(0.01));
    CHECK(static_cast<f32>(first[1]) / kDraws == Catch::Approx(0.50F).margin(0.01));
    CHECK(static_cast<f32>(first[2]) / kDraws == Catch::Approx(0.30F).margin(0.01));
}
