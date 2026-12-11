// Lantern Rush's level-up draw (#445): three different upgrades, tiers by the weights; most never run out
// (#463), and five cards stop at a last level (#521).

#include "offer.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <utility>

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

// Nothing taken yet.
const std::array<u32, kUpgradeCount> kNoneTaken{};

// The cards with a last level, and what that level is.
constexpr std::array<std::pair<Upgrade, u32>, 8> kCapped{{{Upgrade::Ghost, kGhostLevels},
                                                          {Upgrade::Shield, kShieldLevels},
                                                          {Upgrade::Orbit, kOrbitLevels},
                                                          {Upgrade::Swarm, kSwarmLevels},
                                                          {Upgrade::Ricochet, kRicochetLevels},
                                                          {Upgrade::FireRate, kQuickDrawLevels},
                                                          {Upgrade::Pulse, kShockwaveLevels},
                                                          {Upgrade::ExtraBolt, kMultishotLevels}}};

} // namespace

TEST_CASE("Level-up offer: three different upgrades, the first card's tier by the weights", "[offer]") {
    Random random;
    std::array<u32, kRarityCount> first{};
    constexpr u32 kDraws = 100'000;
    u32 repeats = 0;
    u32 withEpic = 0;
    for (u32 draw = 0; draw < kDraws; ++draw) {
        const Offer offer = drawOffer(random, kNoneTaken);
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
    // The rarest are the epic cards, which share one twentieth of the slots: about 600 each over these draws.
    for (u32 draw = 0; draw < 20'000; ++draw) {
        const Offer offer = drawOffer(random, kNoneTaken);
        for (u32 i = 0; i < offer.count; ++i) {
            ++offered[static_cast<usize>(offer.choices[i])];
        }
    }
    for (const u32 times : offered) {
        CHECK(times > 400);
    }
}

TEST_CASE("Level-up offer: the card says what a level does", "[offer]") {
    CHECK(upgradeText(Upgrade::Embers, kMaxEmbers) == "Fire spirits: one more flame circling you");
    CHECK(upgradeText(Upgrade::Embers, kMaxEmbers + 1) == "Fire spirits: hotter flames");
    // The capped cards say the same at every level they have: nothing changes past a last level.
    CHECK(upgradeText(Upgrade::ExtraBolt, 1) == "Multishot: +1 arrow");
    CHECK(upgradeText(Upgrade::ExtraBolt, kMultishotLevels) == "Multishot: +1 arrow");
    CHECK(upgradeText(Upgrade::Ricochet, kRicochetLevels) == "Ricochet: arrows bounce on");
    CHECK(upgradeText(Upgrade::Pierce, 50) == "Piercing arrows: pass one more goblin");
}

TEST_CASE("Level-up offer: a boss chest holds the rare ones far more often", "[offer]") {
    Random random;
    std::array<u32, kRarityCount> first{};
    constexpr u32 kDraws = 100'000;
    for (u32 draw = 0; draw < kDraws; ++draw) {
        ++first[static_cast<usize>(rarityOf(drawOffer(random, kNoneTaken, kBossWeights).choices[0]))];
    }
    CHECK(static_cast<f32>(first[0]) / kDraws == Catch::Approx(0.10F).margin(0.01));
    CHECK(static_cast<f32>(first[1]) / kDraws == Catch::Approx(0.45F).margin(0.01));
    CHECK(static_cast<f32>(first[2]) / kDraws == Catch::Approx(0.45F).margin(0.01));
}

TEST_CASE("Level-up offer: six cards have a last level, the others have none", "[offer]") {
    CHECK(kShieldLevels == 5);
    CHECK(kRicochetLevels == 5);
    CHECK(kQuickDrawLevels == 7);
    CHECK(kShockwaveLevels == 3);
    CHECK(kMultishotLevels == 4);
    CHECK(kGhostLevels == 10);
    for (usize i = 0; i < kUpgradeCount; ++i) {
        const auto upgrade = static_cast<Upgrade>(i);
        u32 last = 0;
        for (const auto& [capped, level] : kCapped) {
            if (capped == upgrade) {
                last = level;
            }
        }
        // A card is at its last level when it has one and `level` reaches it.
        CHECK(atLastLevel(upgrade, last + 100) == (last != 0));
        CHECK_FALSE(atLastLevel(upgrade, 0));
        if (last != 0) {
            CHECK_FALSE(atLastLevel(upgrade, last - 1));
            CHECK(atLastLevel(upgrade, last));
        }
    }
}

TEST_CASE("Level-up offer: a card at its last level is not offered again", "[offer]") {
    Random random;
    std::array<u32, kUpgradeCount> taken{};
    for (const auto& [upgrade, level] : kCapped) {
        taken[static_cast<usize>(upgrade)] = level;
    }
    for (u32 draw = 0; draw < 5000; ++draw) {
        for (const std::array<u32, kRarityCount>& weights : {kLevelWeights, kBossWeights}) {
            const Offer offer = drawOffer(random, taken, weights);
            // Still a full offer of different cards: the uncapped cards fill it.
            REQUIRE(offer.count == kOfferSize);
            for (u32 i = 0; i < offer.count; ++i) {
                for (const auto& [upgrade, level] : kCapped) {
                    REQUIRE(offer.choices[i] != upgrade);
                }
            }
        }
    }
}

TEST_CASE("Level-up offer: a card one level short of its last is still offered", "[offer]") {
    Random random;
    std::array<u32, kUpgradeCount> taken{};
    for (const auto& [upgrade, level] : kCapped) {
        taken[static_cast<usize>(upgrade)] = level - 1;
    }
    std::array<u32, kUpgradeCount> offered{};
    // Enough draws that even an epic card, one of five, shows about 600 times.
    for (u32 draw = 0; draw < 20'000; ++draw) {
        const Offer offer = drawOffer(random, taken);
        for (u32 i = 0; i < offer.count; ++i) {
            ++offered[static_cast<usize>(offer.choices[i])];
        }
    }
    for (const auto& [upgrade, level] : kCapped) {
        CHECK(offered[static_cast<usize>(upgrade)] > 400);
    }
}

TEST_CASE("Level-up offer: a locked card is never offered (#443)", "[offer]") {
    Random random;
    std::array<bool, kUpgradeCount> locked{};
    locked[static_cast<usize>(Upgrade::Bomb)] = true;
    locked[static_cast<usize>(Upgrade::Ghost)] = true;
    locked[static_cast<usize>(Upgrade::Shield)] = true;
    for (u32 draw = 0; draw < 5'000; ++draw) {
        const Offer offer = drawOffer(random, kNoneTaken, kLevelWeights, locked);
        CHECK(offer.count == kOfferSize);
        for (u32 i = 0; i < offer.count; ++i) {
            CHECK_FALSE(locked[static_cast<usize>(offer.choices[i])]);
        }
    }
    // A boss chest leaves them out too.
    for (u32 draw = 0; draw < 5'000; ++draw) {
        const Offer offer = drawOffer(random, kNoneTaken, kBossWeights, locked);
        for (u32 i = 0; i < offer.count; ++i) {
            CHECK_FALSE(locked[static_cast<usize>(offer.choices[i])]);
        }
    }
}

TEST_CASE("Level-up offer: nothing locked is the offer as before (#443)", "[offer]") {
    Random first;
    Random second;
    const std::array<bool, kUpgradeCount> none{};
    for (u32 draw = 0; draw < 200; ++draw) {
        const Offer plain = drawOffer(first, kNoneTaken);
        const Offer open = drawOffer(second, kNoneTaken, kLevelWeights, none);
        CHECK(plain.choices == open.choices);
    }
}
