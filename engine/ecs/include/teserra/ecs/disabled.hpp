#pragma once

// Switched-off entities (docs/architecture/ecs.md#entity-pools): an entity with the Disabled tag still
// exists, with its components, but views leave it out as if it were not there.

#include <teserra/ecs/type_key.hpp>

namespace teserra::ecs {

/// The tag of a switched-off entity. World::disable() and enable() add and remove it. Every view skips the
/// entities that have it, so the systems, the renderer and collision never see them; a view that names
/// Disabled (`view<Disabled>()` or `exclude<Disabled>`) sees them as it asks.
struct Disabled {};

} // namespace teserra::ecs

TESERRA_COMPONENT(teserra::ecs::Disabled, "Disabled");
