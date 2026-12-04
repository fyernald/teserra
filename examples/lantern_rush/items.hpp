#pragma once

// What the island hands out (#464): items from chests and from fallen goblins, the buffs that last a while
// and their odds. Plain functions and data, tested on their own (items_test.cpp); loot.cpp runs them.

#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace lantern {

enum class Item : teserra::u8 {
    Meat,     ///< heals at once
    Magnet,   ///< all the gold flies to the bearer for a few seconds
    Bracelet, ///< more damage for a while
    Boots,    ///< faster for a while
    Quiver,   ///< shoots faster for a while
    Clone,    ///< two copies of the bearer fight along for a while (#487): only from a chest
    Count,
};

inline constexpr teserra::usize kItemCount = static_cast<teserra::usize>(Item::Count);

struct ItemSpec {
    /// What floats up when it is taken.
    std::string_view name;
    /// Its card in a chest's choice (#486): the title, what it does and how rare it looks.
    std::string_view title;
    std::string_view detail;
    Rarity rarity = Rarity::Common;
    /// How long it lasts; 0 for what acts at once.
    teserra::f32 seconds = 0.0F;
    /// How often a fallen goblin drops it, and a chest holds it, out of all the weights together.
    teserra::u32 dropWeight = 1;
    teserra::u32 chestWeight = 1;
};

/// In the order of Item.
inline constexpr std::array<ItemSpec, kItemCount> kItems{{
    {.name = "Healed!",
     .title = "Meat",
     .detail = "Heal 30% of your health",
     .dropWeight = 45,
     .chestWeight = 20},
    {.name = "Magnet!",
     .title = "Magnet",
     .detail = "All the gold flies to you",
     .rarity = Rarity::Rare,
     .seconds = 4.0F,
     .dropWeight = 5,
     .chestWeight = 20},
    {.name = "More damage!",
     .title = "Bracelet",
     .detail = "+40% damage",
     .seconds = 15.0F,
     .dropWeight = 15,
     .chestWeight = 20},
    {.name = "Faster feet!",
     .title = "Boots",
     .detail = "Move 30% faster",
     .seconds = 15.0F,
     .dropWeight = 20,
     .chestWeight = 20},
    {.name = "Faster bow!",
     .title = "Quiver",
     .detail = "Shoot faster",
     .seconds = 15.0F,
     .dropWeight = 15,
     .chestWeight = 20},
    {.name = "Clones!",
     .title = "Clones",
     .detail = "Two copies of you join the fight",
     .rarity = Rarity::Epic,
     .seconds = 15.0F,
     .dropWeight = 0,
     .chestWeight = 6},
}};

namespace balance {

/// The chance a fallen goblin drops an item besides its gold.
inline constexpr teserra::f32 kDropChance = 0.012F;
/// What meat heals, as a share of the most health.
inline constexpr teserra::f32 kMeatHeals = 0.3F;
inline constexpr teserra::f32 kBraceletDamage = 1.4F;
inline constexpr teserra::f32 kBootsSpeed = 1.3F;
/// What the quiver leaves of the time between shots.
inline constexpr teserra::f32 kQuiverInterval = 0.65F;
/// What a clone's arrows and pulses do of the bearer's damage, and how far to each side it keeps.
inline constexpr teserra::f32 kCloneDamage = 0.4F;
inline constexpr teserra::f32 kCloneSpread = 1.4F;
/// When the first chest appears, how often another does and how many wait at most.
inline constexpr teserra::f32 kFirstChestSeconds = 20.0F;
inline constexpr teserra::f32 kChestEverySeconds = 45.0F;
inline constexpr teserra::u32 kMaxChests = 3;
inline constexpr teserra::u32 kMaxPickups = 24;
/// The demo gets a chest this often, holding every item in turn, so it shows them all.
inline constexpr teserra::f32 kDemoChestEverySeconds = 8.0F;

} // namespace balance

/// The item `roll` (in [0, 1)) lands on by the weights `weight` picks.
[[nodiscard]] constexpr Item pickItem(teserra::f32 roll, teserra::u32 ItemSpec::* weight) {
    teserra::u32 total = 0;
    for (const ItemSpec& item : kItems) {
        total += item.*weight;
    }
    auto left = static_cast<teserra::u32>(roll * static_cast<teserra::f32>(total));
    for (teserra::usize i = 0; i < kItemCount; ++i) {
        if (left < kItems[i].*weight) {
            return static_cast<Item>(i);
        }
        left -= kItems[i].*weight;
    }
    return Item::Meat;
}

/// How many items a chest offers to choose from.
inline constexpr teserra::usize kChestChoices = 3;

/// Different items for a chest's choice (#486), drawn by the chest weights; `random()` returns a number in
/// [0, 1).
template <typename Random>
[[nodiscard]] std::array<Item, kChestChoices> drawItems(Random&& random) {
    std::array<bool, kItemCount> taken{};
    std::array<Item, kChestChoices> drawn{};
    for (Item& slot : drawn) {
        teserra::u32 total = 0;
        for (teserra::usize i = 0; i < kItemCount; ++i) {
            total += taken[i] ? 0U : kItems[i].chestWeight;
        }
        auto left = static_cast<teserra::u32>(random() * static_cast<teserra::f32>(total));
        for (teserra::usize i = 0; i < kItemCount; ++i) {
            if (taken[i]) {
                continue;
            }
            slot = static_cast<Item>(i);
            if (left < kItems[i].chestWeight) {
                break;
            }
            left -= kItems[i].chestWeight;
        }
        taken[static_cast<teserra::usize>(slot)] = true;
    }
    return drawn;
}

/// The seconds left of every item that lasts.
struct Buffs {
    std::array<teserra::f32, kItemCount> left{};

    /// Taking one again starts its time over; it does not stack.
    void take(Item item) noexcept {
        const auto at = static_cast<teserra::usize>(item);
        left[at] = std::max(left[at], kItems[at].seconds);
    }
    void tick(teserra::f32 dt) noexcept {
        for (teserra::f32& seconds : left) {
            seconds = std::max(0.0F, seconds - dt);
        }
    }
    [[nodiscard]] bool active(Item item) const noexcept {
        return left[static_cast<teserra::usize>(item)] > 0.0F;
    }
};

} // namespace lantern
