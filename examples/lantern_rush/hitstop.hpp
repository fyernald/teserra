#pragma once

// Which of the freezes asked for happen (#507). A bursting barrel goblin freezes the round for a moment; late
// in a round they burst several times a second, and freeze after freeze reads as a stutter, so those short
// ones are kept apart. The long ones, a chief's, always happen. Plain functions, tested on their own
// (hitstop_test.cpp).

#include <teserra/core/types.hpp>

namespace lantern {

namespace balance {

/// A freeze this long or shorter is a small one; a chief's moves and fall ask for longer.
inline constexpr teserra::f32 kSmallHitStop = 0.05F;
/// Seconds of the round between two small ones.
inline constexpr teserra::f32 kSmallHitStopGap = 2.0F;

} // namespace balance

struct HitStops {
    /// The round's second of the last small freeze; long ago as a round starts.
    teserra::f32 lastSmall = -balance::kSmallHitStopGap;
};

/// How long the round freezes when `asked` seconds are asked for at its second `now`: all of it, or 0.
inline teserra::f32 allowedHitStop(HitStops& stops, teserra::f32 asked, teserra::f32 now) {
    if (asked > balance::kSmallHitStop) {
        return asked;
    }
    if (asked <= 0.0F || now - stops.lastSmall < balance::kSmallHitStopGap) {
        return 0.0F;
    }
    stops.lastSmall = now;
    return asked;
}

} // namespace lantern
