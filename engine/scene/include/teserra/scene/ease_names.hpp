#pragma once

// The names of the easing curves for the components that have an Ease field
// (docs/architecture/ecs.md#scene-files): a scene file and the inspector write "QuadInOut", not 6. The keys
// of a clip file and of a particle curve name their curve the same way, through easeFromName() and
// easeName().

#include <teserra/core/easing.hpp>
#include <teserra/ecs/component_meta.hpp>

#include <optional>
#include <string_view>

TESERRA_ENUM(teserra::Ease, Linear, SineIn, SineOut, SineInOut, QuadIn, QuadOut, QuadInOut, CubicIn, CubicOut,
             CubicInOut, QuartIn, QuartOut, QuartInOut, ExpoIn, ExpoOut, ExpoInOut, BackIn, BackOut,
             BackInOut, ElasticIn, ElasticOut, ElasticInOut, BounceIn, BounceOut, BounceInOut);

namespace teserra::scene {

/// The curve named `name` ("QuadOut"), or nothing when no curve has that name.
[[nodiscard]] inline std::optional<Ease> easeFromName(std::string_view name) noexcept {
    for (const ecs::EnumValue& value : ecs::EnumValues<Ease>::kValues) {
        if (value.name == name) {
            return static_cast<Ease>(value.value);
        }
    }
    return std::nullopt;
}

/// The name of `curve`, as easeFromName() reads it; empty for a value that is not a curve.
[[nodiscard]] inline std::string_view easeName(Ease curve) noexcept {
    for (const ecs::EnumValue& value : ecs::EnumValues<Ease>::kValues) {
        if (value.value == static_cast<i64>(curve)) {
            return value.name;
        }
    }
    return {};
}

} // namespace teserra::scene
