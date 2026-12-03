#pragma once

// The cards of a level-up (#445): three different upgrades, each picked by first rolling its rarity by the
// weights of balance.hpp, then one upgrade of that tier. A pure function of the levels taken and the random
// numbers, so it can be tested on its own (offer_test.cpp).

#include "balance.hpp"

#include <array>
#include <span>

namespace lantern {

inline constexpr teserra::usize kOfferSize = 3;

struct Offer {
    std::array<Upgrade, kOfferSize> choices{};
    /// Cards on offer: fewer than three once most upgrades are maxed.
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

/// Draws an offer from the upgrades not yet at their maximum level. `levels` are the levels taken, indexed by
/// Upgrade; `random()` returns a number in [0, 1). A tier with nothing left to offer falls back to the next
/// lower one, and only if there is nothing below, to the next higher one.
template <typename Random>
[[nodiscard]] Offer drawOffer(std::span<const teserra::u32, kUpgradeCount> levels, Random&& random) {
    std::array<bool, kUpgradeCount> open{};
    for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
        open[i] = levels[i] < kUpgrades[i].maxLevel;
    }
    teserra::u32 totalWeight = 0;
    for (const RaritySpec& tier : kRarities) {
        totalWeight += tier.weight;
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
               roll >= kRarities[static_cast<teserra::usize>(rolled)].weight) {
            roll -= kRarities[static_cast<teserra::usize>(rolled)].weight;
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
            break; // every upgrade is maxed or on offer already
        }
        const auto pick =
            std::min(static_cast<teserra::u32>(random() * static_cast<teserra::f32>(count)), count - 1);
        offer.choices[offer.count++] = static_cast<Upgrade>(found[pick]);
        open[found[pick]] = false;
    }
    return offer;
}

} // namespace lantern
