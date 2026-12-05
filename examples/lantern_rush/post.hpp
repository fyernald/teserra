#pragma once

// How the game drives the engine's post-processing (post.cpp): how much bright things glow, and what darkens
// the corners. Only the rules here.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <initializer_list>

namespace lantern {

namespace balance {

/// The base look's bloom: so high a threshold that grass and sand stay crisp and only flames, ghosts and gold
/// glow, softly.
inline constexpr teserra::f32 kBloomThreshold = 0.9F;
inline constexpr teserra::f32 kBloomIntensity = 0.45F;
/// The threshold a blaze (an EPIC card's arrival, a frenzy) lowers it to.
inline constexpr teserra::f32 kBlazeThreshold = 0.55F;
/// The corners are always this much darker: they calm the picture (#520).
inline constexpr teserra::f32 kVignette = 0.42F;
inline constexpr teserra::Color kVignetteColor{.r = 0.0F, .g = 0.03F, .b = 0.06F, .a = 1.0F};
/// Below this share of health the corners redden and close in (#436), up to kWoundedVignette with none left.
inline constexpr teserra::f32 kWounded = 0.55F;
inline constexpr teserra::f32 kWoundedVignette = 0.75F;
/// Where the vignette starts, from the middle (0) to the corners (1): unhurt, and with no health left.
inline constexpr teserra::f32 kVignetteStart = 0.3F;
inline constexpr teserra::f32 kWoundedStart = 0.12F;

} // namespace balance

/// What the bloom is set to.
struct Glow {
    teserra::f32 threshold = balance::kBloomThreshold;
    teserra::f32 intensity = balance::kBloomIntensity;
};

/// The bloom with an arrival's blaze (`arrival`, 0 to 1) and a frenzy's pulse (`frenzy`, 0 to 1).
[[nodiscard]] constexpr Glow glowOf(teserra::f32 arrival, teserra::f32 frenzy) {
    const teserra::f32 blaze = std::clamp(std::max(0.9F * arrival, 0.35F * frenzy), 0.0F, 0.9F);
    // The threshold is all the way down from a blaze of 0.35 on.
    const teserra::f32 lowered = std::min(blaze / 0.35F, 1.0F);
    return {.threshold =
                balance::kBloomThreshold + ((balance::kBlazeThreshold - balance::kBloomThreshold) * lowered),
            .intensity = balance::kBloomIntensity + (blaze * (1.0F - balance::kBloomIntensity))};
}

/// Something that wants the corners dark.
struct Shade {
    teserra::f32 strength = 0.0F;
    teserra::Color color{};
};

/// How hurt the bearer looks with `health` as a share of the most: 0 until balance::kWounded, 1 with none
/// left.
[[nodiscard]] constexpr teserra::f32 woundOf(teserra::f32 health) {
    return std::clamp((balance::kWounded - health) / balance::kWounded, 0.0F, 1.0F);
}

/// What a wound of `wound` (woundOf) asks of the corners.
[[nodiscard]] constexpr Shade woundShade(teserra::f32 wound) {
    return {.strength = wound > 0.0F
                            ? balance::kVignette + ((balance::kWoundedVignette - balance::kVignette) * wound)
                            : 0.0F,
            .color = {.r = 0.3F, .g = 0.0F, .b = 0.01F, .a = 1.0F}};
}

/// Where the vignette starts for a wound of `wound`.
[[nodiscard]] constexpr teserra::f32 vignetteStart(teserra::f32 wound) {
    return balance::kVignetteStart + ((balance::kWoundedStart - balance::kVignetteStart) * wound);
}

/// The one vignette of a frame: the strongest of `shades` over the base one. Its color comes in as it nears
/// the base's strength, so that nothing snaps when one takes over.
[[nodiscard]] constexpr Shade vignetteOf(std::initializer_list<Shade> shades) {
    Shade strongest{};
    for (const Shade& each : shades) {
        if (each.strength > strongest.strength) {
            strongest = each;
        }
    }
    const teserra::f32 own = std::clamp(strongest.strength / balance::kVignette, 0.0F, 1.0F);
    const auto toward = [own](teserra::f32 base, teserra::f32 other) {
        return base + ((other - base) * own);
    };
    return {.strength = std::max(strongest.strength, balance::kVignette),
            .color = {.r = toward(balance::kVignetteColor.r, strongest.color.r),
                      .g = toward(balance::kVignetteColor.g, strongest.color.g),
                      .b = toward(balance::kVignetteColor.b, strongest.color.b),
                      .a = 1.0F}};
}

} // namespace lantern
