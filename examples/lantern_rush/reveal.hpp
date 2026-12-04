#pragma once

// An EPIC card's arrival (#491): how its blaze of light and post-processing rise and die out, and how far it
// throws the cards. Plain functions, tested on their own (reveal_test.cpp).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <cmath>

namespace lantern {

namespace balance {

/// Real seconds an arrival lasts, of which it takes this long to reach full strength.
inline constexpr teserra::f32 kArrivalSeconds = 1.2F;
inline constexpr teserra::f32 kArrivalRise = 0.08F;
/// How long the cards shake and how far at first, in UI units.
inline constexpr teserra::f32 kQuakeSeconds = 0.5F;
inline constexpr teserra::f32 kQuakeReach = 22.0F;

} // namespace balance

/// How strong the arrival is `since` seconds after it, 0 to 1: up in a blink, then a long fade to nothing.
[[nodiscard]] constexpr teserra::f32 arrivalPulse(teserra::f32 since) {
    if (since < 0.0F || since >= balance::kArrivalSeconds) {
        return 0.0F;
    }
    if (since < balance::kArrivalRise) {
        return since / balance::kArrivalRise;
    }
    const teserra::f32 left =
        1.0F - ((since - balance::kArrivalRise) / (balance::kArrivalSeconds - balance::kArrivalRise));
    return std::max(0.0F, left * left);
}

/// Where the cards are thrown from their places `since` seconds after the arrival: a shake that dies out.
[[nodiscard]] inline teserra::Vec2 cardQuake(teserra::f32 since) {
    if (since < 0.0F || since >= balance::kQuakeSeconds) {
        return teserra::Vec2{0.0F};
    }
    const teserra::f32 left = 1.0F - (since / balance::kQuakeSeconds);
    const teserra::f32 reach = balance::kQuakeReach * left * left;
    return {reach * std::sin(since * 83.0F), reach * 0.7F * std::sin(since * 61.0F)};
}

} // namespace lantern
