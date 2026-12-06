#pragma once

// The cards of a level-up (#445): three different upgrades, each picked by first rolling its rarity by the
// weights of balance.hpp, then one upgrade of that tier. A card at its last level (#521) is not offered. A
// pure function of the levels taken and the random numbers, so it can be tested on its own (offer_test.cpp).

#include "balance.hpp"

#include <algorithm>
#include <array>

namespace lantern {

/// The chances of the tiers, in the order of Rarity: a level-up's, and a boss chest's, which holds the rare
/// ones far more often.
inline constexpr std::array<teserra::u32, kRarityCount> kLevelWeights{
    kRarities[0].weight, kRarities[1].weight, kRarities[2].weight};
inline constexpr std::array<teserra::u32, kRarityCount> kBossWeights{10, 45, 45};

inline constexpr teserra::usize kOfferSize = 3;

struct Offer {
    std::array<Upgrade, kOfferSize> choices{};
    /// Cards on offer: none before the first level-up.
    teserra::u32 count = 0;

    /// The rarest tier among the cards; Common for an empty offer.
    [[nodiscard]] Rarity best() const noexcept {
        Rarity result = Rarity::Common;
        for (teserra::u32 i = 0; i < count; ++i) {
            result = std::max(result, kUpgrades[static_cast<teserra::usize>(choices[i])].rarity);
        }
        return result;
    }
};

/// How many different upgrades a rune can raise: taken at least once and not at their last level (#521).
[[nodiscard]] inline teserra::u32 raisableCards(const std::array<teserra::u32, kUpgradeCount>& levels) {
    teserra::u32 count = 0;
    for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
        count += levels[i] > 0 && !atLastLevel(static_cast<Upgrade>(i), levels[i]) ? 1U : 0U;
    }
    return count;
}

/// Up to three different upgrades among those taken at least once and not at their last level (#521), for a
/// rune (#494): fewer where fewer are held. `random()` returns a number in [0, 1).
template <typename Random>
[[nodiscard]] Offer drawOwned(const std::array<teserra::u32, kUpgradeCount>& levels, Random&& random) {
    std::array<teserra::usize, kUpgradeCount> held{};
    teserra::u32 count = 0;
    for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
        if (levels[i] > 0 && !atLastLevel(static_cast<Upgrade>(i), levels[i])) {
            held[count++] = i;
        }
    }
    Offer offer;
    while (offer.count < kOfferSize && count > 0) {
        const auto pick =
            std::min(static_cast<teserra::u32>(random() * static_cast<teserra::f32>(count)), count - 1);
        offer.choices[offer.count++] = static_cast<Upgrade>(held[pick]);
        held[pick] = held[--count];
    }
    return offer;
}

/// Draws three different upgrades that are not at their last level, given how often each was `taken`;
/// `random()` returns a number in [0, 1). A tier with nothing left for this offer falls back to the next
/// lower one, and only if there is nothing below, to the next higher one, so the offer is full while three
/// cards are left. A card in `locked` (not unlocked yet, #443) is never offered.
template <typename Random>
[[nodiscard]] Offer drawOffer(Random&& random, const std::array<teserra::u32, kUpgradeCount>& taken,
                              const std::array<teserra::u32, kRarityCount>& weights = kLevelWeights,
                              const std::array<bool, kUpgradeCount>& locked = {}) {
    std::array<bool, kUpgradeCount> open{};
    for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
        open[i] = !locked[i] && !atLastLevel(static_cast<Upgrade>(i), taken[i]);
    }
    teserra::u32 totalWeight = 0;
    for (const teserra::u32 weight : weights) {
        totalWeight += weight;
    }
    // The open upgrades of a tier, and how many there are.
    const auto openOf = [&](int tier, std::array<teserra::usize, kUpgradeCount>& found) {
        teserra::u32 count = 0;
        for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
            if (open[i] && static_cast<int>(kUpgrades[i].rarity) == tier) {
                found[count++] = i;
            }
        }
        return count;
    };

    Offer offer;
    while (offer.count < kOfferSize) {
        auto roll = static_cast<teserra::u32>(random() * static_cast<teserra::f32>(totalWeight));
        int rolled = 0;
        while (rolled + 1 < static_cast<int>(kRarityCount) &&
               roll >= weights[static_cast<teserra::usize>(rolled)]) {
            roll -= weights[static_cast<teserra::usize>(rolled)];
            ++rolled;
        }
        std::array<teserra::usize, kUpgradeCount> found{};
        teserra::u32 count = 0;
        // The rolled tier, then lower ones, then higher ones.
        for (int tier = rolled; tier >= 0 && count == 0; --tier) {
            count = openOf(tier, found);
        }
        for (int tier = rolled + 1; tier < static_cast<int>(kRarityCount) && count == 0; ++tier) {
            count = openOf(tier, found);
        }
        if (count == 0) {
            break; // every card that can be offered is on offer already
        }
        const auto pick =
            std::min(static_cast<teserra::u32>(random() * static_cast<teserra::f32>(count)), count - 1);
        offer.choices[offer.count++] = static_cast<Upgrade>(found[pick]);
        open[found[pick]] = false;
    }
    return offer;
}

} // namespace lantern
