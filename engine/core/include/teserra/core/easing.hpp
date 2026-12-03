#pragma once

// Easing curves (https://easings.net): pure functions from a linear progress to an eased one, for tweens,
// UI motion and anything else that moves over time.
//
//   const f32 t = elapsed / duration;                 // 0 to 1
//   const f32 x = from + (to - from) * ease(Ease::BackOut, t);

#include <teserra/core/types.hpp>

namespace teserra {

/// The shape of a motion. "In" starts slowly, "Out" ends slowly, "InOut" does both. Back overshoots, Elastic
/// wobbles and Bounce bounces around the end they are named for, so their values leave [0, 1] on the way
/// (Bounce stays inside it).
enum class Ease : u8 {
    Linear,
    SineIn,
    SineOut,
    SineInOut,
    QuadIn,
    QuadOut,
    QuadInOut,
    CubicIn,
    CubicOut,
    CubicInOut,
    QuartIn,
    QuartOut,
    QuartInOut,
    ExpoIn,
    ExpoOut,
    ExpoInOut,
    BackIn,
    BackOut,
    BackInOut,
    ElasticIn,
    ElasticOut,
    ElasticInOut,
    BounceIn,
    BounceOut,
    BounceInOut,
};

/// The eased value of the progress `t`, which is clamped to [0, 1]. Every curve maps 0 to exactly 0 and 1 to
/// exactly 1.
[[nodiscard]] f32 ease(Ease curve, f32 t) noexcept;

} // namespace teserra
