#pragma once

// The names of the renderer's enums for the components that have such a field
// (docs/architecture/ecs.md#scene-files): a scene file and the inspector write "Additive", not 2.

#include <teserra/ecs/component_meta.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/renderer/text_layout.hpp>

TESERRA_ENUM(teserra::renderer::SpriteBlend, Alpha, Premultiplied, Additive);
TESERRA_ENUM(teserra::renderer::TextAlign, Left, Center, Right);
TESERRA_ENUM(teserra::renderer::AnimationMode, Loop, Once, PingPong);
