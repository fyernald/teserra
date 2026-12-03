#include <teserra/scene/camera_shake.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>

#include <cmath>

namespace teserra::scene {

namespace {

// A pseudo-random value in [-1, 1] for step `step` of the sequence `seed`.
f32 noiseAt(u32 seed, u32 step) noexcept {
    u32 x = seed ^ (step * 0x9E3779B1U);
    x ^= x >> 15U;
    x *= 0x2C1B3C6DU;
    x ^= x >> 12U;
    x *= 0x297A2D39U;
    x ^= x >> 15U;
    return (static_cast<f32>(x >> 8U) / static_cast<f32>(1U << 23U)) - 1.0F;
}

// Smooth value noise: noiseAt() at whole `x`, eased between them.
f32 smoothNoise(u32 seed, f32 x) noexcept {
    const f32 whole = std::floor(x);
    const f32 part = x - whole;
    const auto step = static_cast<u32>(whole);
    const f32 blend = part * part * (3.0F - (2.0F * part));
    return (noiseAt(seed, step) * (1.0F - blend)) + (noiseAt(seed, step + 1U) * blend);
}

// The shake's clock wraps after this long, so it never loses precision.
constexpr f32 kWrapSeconds = 600.0F;

} // namespace

ShakeOffset shakeOffset(const CameraShake& shake) noexcept {
    const f32 trauma = std::clamp(shake.trauma, 0.0F, 1.0F);
    if (trauma <= 0.0F) {
        return {};
    }
    const f32 amount = trauma * trauma;
    const f32 at = std::max(shake.time * shake.frequency, 0.0F);
    return {.offset = Vec2{smoothNoise(shake.seed, at), smoothNoise(shake.seed + 0x51F1U, at)} *
                      (amount * shake.maxOffset),
            .roll = smoothNoise(shake.seed + 0xA3E7U, at) * amount * shake.maxRoll};
}

void cameraShakeSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().unscaledDeltaSeconds();
    for (auto [entity, shake] : context.view<CameraShake>()) {
        shake.time = std::fmod(shake.time + dt, kWrapSeconds);
        shake.trauma = std::max(0.0F, shake.trauma - (shake.decayPerSecond * dt));
    }
}

} // namespace teserra::scene
