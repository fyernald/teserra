#pragma once

// The relics (#499): at the start of a round the bearer takes one of three, each a strength with a price.
// Here what each does, as numbers and plain functions tested on their own (relics_test.cpp); relics.cpp deals
// them and gameplay applies them where the numbers are used.

#include <teserra/core/types.hpp>

#include <array>
#include <string_view>

namespace lantern {

enum class Relic : teserra::u8 {
    GlassLantern,
    MagnetCharm,
    WindBoots,
    TreasureKey,
    HuntersMark,
    EmberHeart
};
inline constexpr teserra::usize kRelicCount = 6;
inline constexpr teserra::usize kRelicChoices = 3;

/// What a relic changes: each number is times the usual.
struct RelicEffects {
    teserra::f32 damage = 1.0F;      ///< to goblins
    teserra::f32 chiefDamage = 1.0F; ///< to Goblin Chiefs
    teserra::f32 health = 1.0F;      ///< the most the bearer has
    teserra::f32 healing = 1.0F;
    teserra::f32 reach = 1.0F; ///< of gathering gold
    teserra::f32 speed = 1.0F;
    teserra::f32 dashRecovery = 1.0F;
    teserra::f32 goblinSpeed = 1.0F;
    teserra::f32 goblinHealth = 1.0F;
    bool chest = false;        ///< one waits at the start
    bool burningSteps = false; ///< the card, from the start
};

struct RelicSpec {
    std::string_view name;
    std::string_view good;
    std::string_view price;
    RelicEffects effects{};
};

/// In the order of Relic.
inline constexpr std::array<RelicSpec, kRelicCount> kRelics{{
    {.name = "Glass lantern",
     .good = "40% more damage",
     .price = "30% less health",
     .effects = {.damage = 1.4F, .chiefDamage = 1.4F, .health = 0.7F}},
    {.name = "Magnet charm",
     .good = "Gather gold from twice as far",
     .price = "faster goblins",
     .effects = {.reach = 2.0F, .goblinSpeed = 1.1F}},
    {.name = "Wind boots",
     .good = "Faster feet, dashes sooner",
     .price = "20% less health",
     .effects = {.health = 0.8F, .speed = 1.2F, .dashRecovery = 1.4F}},
    {.name = "Treasure key",
     .good = "A chest at the start",
     .price = "tougher goblins",
     .effects = {.goblinHealth = 1.2F, .chest = true}},
    {.name = "Hunter's mark",
     .good = "Double damage to chiefs",
     .price = "less to the rest",
     .effects = {.damage = 0.9F, .chiefDamage = 2.0F}},
    {.name = "Ember heart",
     .good = "Burning steps from the start",
     .price = "healing halved",
     .effects = {.healing = 0.5F, .burningSteps = true}},
}};

/// Three different relics; `random()` returns a number in [0, 1).
template <typename Random>
[[nodiscard]] std::array<Relic, kRelicChoices> drawRelics(Random&& random) {
    std::array<Relic, kRelicCount> left{};
    for (teserra::usize i = 0; i < kRelicCount; ++i) {
        left[i] = static_cast<Relic>(i);
    }
    std::array<Relic, kRelicChoices> drawn{};
    teserra::usize count = kRelicCount;
    for (Relic& each : drawn) {
        auto pick = static_cast<teserra::usize>(random() * static_cast<teserra::f32>(count));
        pick = pick < count ? pick : count - 1;
        each = left[pick];
        left[pick] = left[--count];
    }
    return drawn;
}

} // namespace lantern
