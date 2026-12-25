#pragma once

// The name of an entity (docs/architecture/ecs.md#scene-files, #1019): what people read in a tool's list of
// entities or in a log. Scene files save it. A game finds no entity by it: a name need not be unique, and it
// may change at any time.
//
//   world.add<Name>(player, Name{.value = "Player"});

#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string>

namespace teserra::scene {

/// What people call an entity. Not unique, and not a key: an entity is found by its StableId or its handle.
struct Name {
    /// The name, UTF-8; empty is none.
    std::string value;
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Name, "Name");
TESERRA_FIELDS(teserra::scene::Name, value);
