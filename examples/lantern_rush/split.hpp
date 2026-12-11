#pragma once

// The splitter (#441): a big, slow goblin that bursts into small ones when it falls. Only the rules are here,
// plain functions tested on their own (split_test.cpp); gameplay.cpp makes the splitters and the pieces.

#include <teserra/core/types.hpp>

#include <cmath>

namespace lantern {

namespace balance {

/// The heat from which splitters join the crowd (the elites come at 4), and when a demo meets them.
inline constexpr teserra::f32 kSplittersFromHeat = 3.5F;
inline constexpr teserra::f32 kDemoSplittersFromHeat = 0.5F;
/// The share of the crowd they are once they join, taken before the plain kinds.
inline constexpr teserra::f32 kSplitterShare = 0.06F;
/// How many small goblins one leaves, and how far from where it fell they land.
inline constexpr teserra::u32 kSplitPieces = 3;
inline constexpr teserra::f32 kSplitScatter = 0.8F;
/// The pieces are as tough as this many times a fragile goblin, so a burst is a crowd to clear, not a wall.
inline constexpr teserra::f32 kSplitToughness = 0.8F;

} // namespace balance

/// Whether the crowd makes a splitter at `heat`, given a roll in [0, 1) of its own.
[[nodiscard]] constexpr bool splitterJoins(teserra::f32 heat, teserra::f32 fromHeat, teserra::f32 roll) {
    return heat >= fromHeat && roll < balance::kSplitterShare;
}

/// Where piece number `index` of `count` lands, as a step from where the splitter fell: evenly round a ring,
/// turned by `turn` (in turns, from a roll in [0, 1)) so two bursts do not look alike.
struct SplitStep {
    teserra::f32 x = 0.0F;
    teserra::f32 y = 0.0F;
};

[[nodiscard]] inline SplitStep splitStep(teserra::u32 index, teserra::u32 count, teserra::f32 turn) {
    constexpr teserra::f32 kTau = 6.2831853F;
    const teserra::f32 angle =
        kTau * ((static_cast<teserra::f32>(index) / static_cast<teserra::f32>(count)) + turn);
    return {.x = std::cos(angle) * balance::kSplitScatter, .y = std::sin(angle) * balance::kSplitScatter};
}

} // namespace lantern
