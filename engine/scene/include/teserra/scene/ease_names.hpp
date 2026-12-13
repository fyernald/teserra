#pragma once

// The names of the easing curves for the components that have an Ease field
// (docs/architecture/ecs.md#scene-files): a scene file and the inspector write "QuadInOut", not 6.

#include <teserra/core/easing.hpp>
#include <teserra/ecs/component_meta.hpp>

TESERRA_ENUM(teserra::Ease, Linear, SineIn, SineOut, SineInOut, QuadIn, QuadOut, QuadInOut, CubicIn, CubicOut,
             CubicInOut, QuartIn, QuartOut, QuartInOut, ExpoIn, ExpoOut, ExpoInOut, BackIn, BackOut,
             BackInOut, ElasticIn, ElasticOut, ElasticInOut, BounceIn, BounceOut, BounceInOut);
