#include "text_effects.hpp"

#include <cmath>
#include <numbers>

namespace teserra::scene {

namespace {

constexpr f32 kWaveHeight = 0.1F;       // ems
constexpr f64 kWavesPerSecond = 1.0;    // how often a glyph goes up and down
constexpr f64 kWaveStep = 0.08;         // of a wave, from a glyph to the next
constexpr f32 kShakeReach = 0.05F;      // ems, in x and in y
constexpr f64 kShakesPerSecond = 20.0;  // new places a second
constexpr f64 kRainbowsPerSecond = 0.4; // cycles of the hue
constexpr f64 kRainbowStep = 0.06;      // of a cycle, from a glyph to the next
static_assert(kWaveHeight + kShakeReach <= kTextEffectReach + 1.0e-6F);

// The part of `value` after the point, 0 to 1, taken in f64 so that a long play time stays exact.
f32 fraction(f64 value) noexcept {
    return static_cast<f32>(value - std::floor(value));
}

// SplitMix64's mixing: neighboring inputs give unrelated outputs.
u64 mix(u64 value) noexcept {
    value += 0x9E3779B97F4A7C15U;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9U;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBU;
    return value ^ (value >> 31U);
}

// -1 to 1 from 16 bits.
f32 signedUnit(u64 bits) noexcept {
    return (static_cast<f32>(bits & 0xFFFFU) / 32767.5F) - 1.0F;
}

} // namespace

Vec2 textEffectOffset(TextEffects effects, u32 index, f64 seconds) noexcept {
    Vec2 offset{0.0F};
    if (effects.wave) {
        const f32 phase = fraction((seconds * kWavesPerSecond) - (static_cast<f64>(index) * kWaveStep));
        offset.y += std::sin(phase * 2.0F * std::numbers::pi_v<f32>) * kWaveHeight;
    }
    if (effects.shake) {
        const u64 step = static_cast<u64>(seconds * kShakesPerSecond);
        const u64 random = mix((step << 20U) ^ index);
        offset += Vec2{signedUnit(random), signedUnit(random >> 16U)} * kShakeReach;
    }
    return offset;
}

Color rainbowColor(f32 hue) noexcept {
    const auto channel = [hue](f32 shift) {
        return 0.5F + (0.5F * std::cos((hue - shift) * 2.0F * std::numbers::pi_v<f32>));
    };
    return {.r = channel(0.0F), .g = channel(1.0F / 3.0F), .b = channel(2.0F / 3.0F), .a = 1.0F};
}

f32 rainbowHue(u32 index, f64 seconds) noexcept {
    return fraction((seconds * kRainbowsPerSecond) - (static_cast<f64>(index) * kRainbowStep));
}

} // namespace teserra::scene
