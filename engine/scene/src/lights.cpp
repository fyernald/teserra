#include <teserra/scene/lights.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

namespace {

// A pseudo-random value in [0, 1) for step `step` of the sequence `seed`.
f32 valueAt(u32 seed, u32 step) noexcept {
    u32 x = (seed * 0x9E3779B1U) ^ (step * 0x85EBCA77U);
    x ^= x >> 15U;
    x *= 0x2C1B3C6DU;
    x ^= x >> 12U;
    x *= 0x297A2D39U;
    x ^= x >> 15U;
    return static_cast<f32>(x >> 8U) / static_cast<f32>(1U << 24U);
}

} // namespace

f32 flickerFactor(const PointLight2D& light, u32 seed, f64 seconds) noexcept {
    const f32 amount = std::clamp(light.flicker, 0.0F, 1.0F);
    if (amount <= 0.0F) {
        return 1.0F;
    }
    // Smooth value noise over the flickers since the scene started. The 0 comes first so a NaN rate is 0.
    const f64 at = std::max(0.0, seconds * static_cast<f64>(light.flickerRate));
    const f64 whole = std::floor(at);
    const auto part = static_cast<f32>(at - whole);
    const auto step = static_cast<u32>(static_cast<u64>(whole));
    const f32 blend = part * part * (3.0F - (2.0F * part));
    return 1.0F - (amount * math::lerp(valueAt(seed, step), valueAt(seed, step + 1U), blend));
}

} // namespace teserra::scene
