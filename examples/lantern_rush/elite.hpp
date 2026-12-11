#pragma once

// Elites (#441): now and then a goblin of the crowd is bigger, tinted and either fast or tough, and a chest
// lies where it falls. Only the rules are here, plain functions tested on their own (elite_test.cpp);
// gameplay.cpp makes them and drops the chest.

#include <teserra/core/types.hpp>

#include <string_view>

namespace lantern {

enum class Elite : teserra::u8 {
    None,
    Fast,
    Tough
};

namespace balance {

/// The heat from which elites come (the spitters join at 3), and when a demo meets them.
inline constexpr teserra::f32 kElitesFromHeat = 4.0F;
inline constexpr teserra::f32 kDemoElitesFromHeat = 0.3F;
/// The share of the crowd they are, once they come: few, since each leaves a chest.
inline constexpr teserra::f32 kEliteShare = 0.025F;
/// How much larger an elite draws.
inline constexpr teserra::f32 kEliteScale = 1.35F;

} // namespace balance

/// What an elite is, as multiples of the goblin it is made of, and the color it is tinted with.
struct EliteSpec {
    std::string_view name;
    teserra::f32 health = 1.0F;
    teserra::f32 speed = 1.0F;
    teserra::f32 r = 1.0F;
    teserra::f32 g = 1.0F;
    teserra::f32 b = 1.0F;
};

[[nodiscard]] constexpr EliteSpec eliteSpec(Elite elite) {
    switch (elite) {
        case Elite::Fast:
            return {.name = "Swift elite", .health = 2.5F, .speed = 1.5F, .r = 1.0F, .g = 0.85F, .b = 0.35F};
        case Elite::Tough:
            return {.name = "Hardy elite", .health = 6.0F, .speed = 0.85F, .r = 1.0F, .g = 0.5F, .b = 0.35F};
        case Elite::None:
            break;
    }
    return {};
}

/// Whether the goblin the crowd makes at `heat` is an elite, from a roll in [0, 1) of its own, and which:
/// the second roll tells fast from tough.
[[nodiscard]] constexpr Elite eliteRoll(teserra::f32 heat, teserra::f32 fromHeat, teserra::f32 roll,
                                        teserra::f32 kindRoll) {
    if (heat < fromHeat || roll >= balance::kEliteShare) {
        return Elite::None;
    }
    return kindRoll < 0.5F ? Elite::Fast : Elite::Tough;
}

} // namespace lantern
