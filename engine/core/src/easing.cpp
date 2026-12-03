#include <teserra/core/easing.hpp>

#include <cmath>
#include <numbers>

namespace teserra {

namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
// Back's overshoot (about 10 %), and the one of its InOut form.
constexpr f32 kBack = 1.70158F;
constexpr f32 kBackInOut = kBack * 1.525F;
// Elastic's periods.
constexpr f32 kElastic = (2.0F * kPi) / 3.0F;
constexpr f32 kElasticInOut = (2.0F * kPi) / 4.5F;

f32 bounceOut(f32 t) noexcept {
    constexpr f32 kScale = 7.5625F;
    constexpr f32 kPart = 2.75F;
    if (t < 1.0F / kPart) {
        return kScale * t * t;
    }
    if (t < 2.0F / kPart) {
        const f32 u = t - (1.5F / kPart);
        return (kScale * u * u) + 0.75F;
    }
    if (t < 2.5F / kPart) {
        const f32 u = t - (2.25F / kPart);
        return (kScale * u * u) + 0.9375F;
    }
    const f32 u = t - (2.625F / kPart);
    return (kScale * u * u) + 0.984375F;
}

// The power curves: In is t^n, Out its mirror, InOut half of each.
f32 powerOut(f32 t, f32 power) noexcept {
    return 1.0F - std::pow(1.0F - t, power);
}

f32 powerInOut(f32 t, f32 power) noexcept {
    return t < 0.5F ? std::pow(2.0F * t, power) * 0.5F : 1.0F - (std::pow(2.0F - (2.0F * t), power) * 0.5F);
}

} // namespace

f32 ease(Ease curve, f32 t) noexcept {
    // The ends exactly, whatever rounding the curve's formula would give there.
    if (!(t > 0.0F)) {
        return 0.0F;
    }
    if (t >= 1.0F) {
        return 1.0F;
    }
    switch (curve) {
        case Ease::Linear:
            return t;
        case Ease::SineIn:
            return 1.0F - std::cos(t * kPi * 0.5F);
        case Ease::SineOut:
            return std::sin(t * kPi * 0.5F);
        case Ease::SineInOut:
            return (1.0F - std::cos(kPi * t)) * 0.5F;
        case Ease::QuadIn:
            return t * t;
        case Ease::QuadOut:
            return powerOut(t, 2.0F);
        case Ease::QuadInOut:
            return powerInOut(t, 2.0F);
        case Ease::CubicIn:
            return t * t * t;
        case Ease::CubicOut:
            return powerOut(t, 3.0F);
        case Ease::CubicInOut:
            return powerInOut(t, 3.0F);
        case Ease::QuartIn:
            return t * t * t * t;
        case Ease::QuartOut:
            return powerOut(t, 4.0F);
        case Ease::QuartInOut:
            return powerInOut(t, 4.0F);
        case Ease::ExpoIn:
            return std::pow(2.0F, (10.0F * t) - 10.0F);
        case Ease::ExpoOut:
            return 1.0F - std::pow(2.0F, -10.0F * t);
        case Ease::ExpoInOut:
            return t < 0.5F ? std::pow(2.0F, (20.0F * t) - 10.0F) * 0.5F
                            : (2.0F - std::pow(2.0F, 10.0F - (20.0F * t))) * 0.5F;
        case Ease::BackIn:
            return ((kBack + 1.0F) * t * t * t) - (kBack * t * t);
        case Ease::BackOut: {
            const f32 u = t - 1.0F;
            return 1.0F + ((kBack + 1.0F) * u * u * u) + (kBack * u * u);
        }
        case Ease::BackInOut: {
            if (t < 0.5F) {
                const f32 u = 2.0F * t;
                return (u * u * (((kBackInOut + 1.0F) * u) - kBackInOut)) * 0.5F;
            }
            const f32 u = (2.0F * t) - 2.0F;
            return ((u * u * (((kBackInOut + 1.0F) * u) + kBackInOut)) + 2.0F) * 0.5F;
        }
        case Ease::ElasticIn:
            return -std::pow(2.0F, (10.0F * t) - 10.0F) * std::sin(((10.0F * t) - 10.75F) * kElastic);
        case Ease::ElasticOut:
            return (std::pow(2.0F, -10.0F * t) * std::sin(((10.0F * t) - 0.75F) * kElastic)) + 1.0F;
        case Ease::ElasticInOut: {
            const f32 wave = std::sin(((20.0F * t) - 11.125F) * kElasticInOut);
            return t < 0.5F ? -(std::pow(2.0F, (20.0F * t) - 10.0F) * wave) * 0.5F
                            : (std::pow(2.0F, 10.0F - (20.0F * t)) * wave * 0.5F) + 1.0F;
        }
        case Ease::BounceIn:
            return 1.0F - bounceOut(1.0F - t);
        case Ease::BounceOut:
            return bounceOut(t);
        case Ease::BounceInOut:
            return t < 0.5F ? (1.0F - bounceOut(1.0F - (2.0F * t))) * 0.5F
                            : (1.0F + bounceOut((2.0F * t) - 1.0F)) * 0.5F;
    }
    return t;
}

} // namespace teserra
