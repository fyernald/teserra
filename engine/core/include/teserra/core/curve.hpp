#pragma once

// Keyed curves: a value at a few times, and an easing curve from each key to the next, sampled at any time.
// One shape for every value that changes over time from data: a field animated by a clip
// (scene/property_animation.hpp) and the size, color and speed of a particle over its life
// (scene/particles.hpp).
//
//   const std::array<CurveKey<f32>, 3> size{{{.time = 0.0F, .value = 0.1F, .ease = Ease::QuadOut},
//                                            {.time = 0.3F, .value = 0.5F},
//                                            {.time = 1.0F, .value = 0.0F}}};
//   const f32 now = sampleCurve<f32>(size, 0.15F); // on the way from 0.1 to 0.5, eased

#include <teserra/core/easing.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <span>

namespace teserra {

/// The value of a curve at `time`, and the easing curve that shapes the way to the next key.
template <typename T>
struct CurveKey {
    /// When the key is reached, in the curve's own unit (seconds for a clip, a share of life for a particle).
    f32 time = 0.0F;
    /// The value at `time`.
    T value{};
    /// The easing curve from this key to the next.
    Ease ease = Ease::Linear;

    /// Whether the two keys are at the same time with the same value and curve.
    friend bool operator==(const CurveKey&, const CurveKey&) = default;
};

/// The value of `keys` at `time`: the first key's value before it, the last key's after it, and between two
/// keys `mix(from, to, t)` with `t` eased by the earlier key's curve. Keys are sorted by time; two keys at
/// one time make a step there. No keys give `T{}`.
template <typename T, typename Mix>
[[nodiscard]] T sampleCurve(std::span<const CurveKey<T>> keys, f32 time, const Mix& mix) {
    if (keys.empty()) {
        return T{};
    }
    if (time <= keys.front().time) {
        return keys.front().value;
    }
    if (time >= keys.back().time) {
        return keys.back().value;
    }
    // The first key after `time`; the one before it starts the segment.
    const auto after = std::upper_bound(keys.begin(), keys.end(), time,
                                        [](f32 at, const CurveKey<T>& key) { return at < key.time; });
    const CurveKey<T>& to = *after;
    const CurveKey<T>& from = *(after - 1);
    const f32 span = to.time - from.time;
    return mix(from.value, to.value, span > 0.0F ? ease(from.ease, (time - from.time) / span) : 1.0F);
}

/// sampleCurve() of a value that math::lerp() mixes: f32, the vectors and Color.
template <typename T>
[[nodiscard]] T sampleCurve(std::span<const CurveKey<T>> keys, f32 time) {
    return sampleCurve(keys, time, [](const T& from, const T& to, f32 t) { return math::lerp(from, to, t); });
}

} // namespace teserra
