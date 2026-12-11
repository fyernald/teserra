#pragma once

// Evolutions (#441): two cards, each taken to its level, combine into a stronger weapon. The cards have no
// level cap, so an evolution asks for a level of each instead of "both maxed". Only the rules are here, plain
// functions tested on their own (evolve_test.cpp); gameplay.cpp announces an evolution and the cards read it.

#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <array>
#include <string_view>

namespace lantern {

enum class Evolution : teserra::u8 {
    Lance, ///< Sharp arrows and Piercing arrows: the Lance of Dawn
    Ring,  ///< Orbit and Shield: the Guardian Ring
    Hive,  ///< Swarm and Might: the Hive
    Count,
};

inline constexpr teserra::usize kEvolutionCount = static_cast<teserra::usize>(Evolution::Count);

namespace balance {

/// The Lance of Dawn: arrows hit this many times as hard and pass this many more goblins.
inline constexpr teserra::f32 kLanceDamage = 1.4F;
inline constexpr teserra::u32 kLancePierce = 3;
/// The Guardian Ring: one more orb, each this many times as large and as hard on goblins.
inline constexpr teserra::f32 kRingScale = 1.5F;
inline constexpr teserra::f32 kRingDamage = 2.0F;
/// The Hive: this many more sparks in a swarm, each this many times as hard.
inline constexpr teserra::u32 kHiveSparks = 3;
inline constexpr teserra::f32 kHiveDamage = 1.5F;

} // namespace balance

/// What an evolution asks for and says: the two cards and the level of each, and the banner when it comes.
struct EvolutionSpec {
    std::string_view name;
    std::string_view banner;
    Upgrade first = Upgrade::Damage;
    teserra::u32 firstLevel = 1;
    Upgrade second = Upgrade::Damage;
    teserra::u32 secondLevel = 1;
};

/// In the order of Evolution.
inline constexpr std::array<EvolutionSpec, kEvolutionCount> kEvolutions{{
    {.name = "Lance of Dawn",
     .banner = "Evolved: Lance of Dawn!",
     .first = Upgrade::Damage,
     .firstLevel = 4,
     .second = Upgrade::Pierce,
     .secondLevel = 3},
    {.name = "Guardian Ring",
     .banner = "Evolved: Guardian Ring!",
     .first = Upgrade::Orbit,
     .firstLevel = 3,
     .second = Upgrade::Shield,
     .secondLevel = 1},
    {.name = "Hive",
     .banner = "Evolved: Hive!",
     .first = Upgrade::Swarm,
     .firstLevel = 3,
     .second = Upgrade::Might,
     .secondLevel = 2},
}};

/// How often each card was taken, indexed by Upgrade.
using CardLevels = std::array<teserra::u32, kUpgradeCount>;

/// Whether `levels` are enough for the evolution.
[[nodiscard]] constexpr bool evolves(const EvolutionSpec& spec, const CardLevels& levels) {
    return levels[static_cast<teserra::usize>(spec.first)] >= spec.firstLevel &&
           levels[static_cast<teserra::usize>(spec.second)] >= spec.secondLevel;
}

/// Which evolutions `levels` have reached.
[[nodiscard]] constexpr std::array<bool, kEvolutionCount> evolutionsOf(const CardLevels& levels) {
    std::array<bool, kEvolutionCount> reached{};
    for (teserra::usize i = 0; i < kEvolutionCount; ++i) {
        reached[i] = evolves(kEvolutions[i], levels);
    }
    return reached;
}

} // namespace lantern
