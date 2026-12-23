#pragma once

// Parallax layers (docs/architecture/ecs.md#game-feel): a layer of sprites or a tilemap that scrolls by a
// factor of the camera's position, and can repeat endlessly.
//
//   // A far hill line that moves at a fifth of the camera's speed and repeats every 32 units:
//   scene.add<ParallaxLayer>(hills, ParallaxLayer{.factor = {0.2F, 1.0F}, .repeat = {32.0F, 0.0F}});

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Moves the Transform (x and y) of the root entity it is on, so that its picture scrolls on the screen by
/// `factor` times the camera's movement: with a factor of 0.5 it moves at half the camera's speed, 1 is an
/// ordinary part of the world and 0 stays where it is on the screen. The children of the entity (the sprites
/// of the layer) move with it, and z stays the game's, so it also orders the layers.
///
/// The system follows the view of the camera as it is drawn, after its zoom and limits (CameraLimits), so a
/// layer stops at the edge of a level with the camera. The size of the view is the one of the last frame:
/// the layer does not use the limits in the first frame of the App, and not at all without a render target
/// (a headless run).
struct ParallaxLayer {
    /// The camera whose view the layer follows; null takes the first camera of the scene.
    ecs::Entity camera{};
    /// How much of the camera's movement the picture shows, per axis.
    Vec2 factor{0.5F};
    /// Where the layer is, in world units, when the view is centered on the origin.
    Vec2 origin{0.0F};
    /// The size, in world units, of the part of the picture that repeats, per axis; 0 or less does not
    /// repeat on that axis. The layer then stays within half a repeat of the view's center, and its picture
    /// has to cover the view plus half a repeat to each side of the entity (a few copies of the repeating
    /// part, side by side); nothing else is needed for the view never to show a gap.
    Vec2 repeat{0.0F};
};

/// Where a layer is for a view centered on `view`: `origin + view * (1 - factor)` on an axis that does not
/// repeat. On one that does, the same picture position moved by whole repeats until the entity is within
/// half a repeat of `view`, which looks exactly the same.
[[nodiscard]] Vec2 parallaxPosition(Vec2 view, const ParallaxLayer& layer) noexcept;

/// The name the parallax system is registered under, to order a game's systems around it.
inline constexpr std::string_view kParallaxSystemName = "teserra.parallax";

/// Moves every ParallaxLayer. Registered by Scene in PostUpdate, after the camera follow and zoom and before
/// the transform system.
void parallaxSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::ParallaxLayer, "ParallaxLayer");
TESERRA_FIELDS(teserra::scene::ParallaxLayer, camera, factor, origin, repeat);
