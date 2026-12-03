#pragma once

// The island: assets/maps/arena.tmj as a tilemap with its foam, water rocks, trees and buildings, what can be
// walked on it, and the flow field the goblins follow to the bearer.

#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/teserra.hpp>

#include "art.hpp"
#include "crowd.hpp"

#include <memory>

namespace lantern {

/// Sprite layers, bottom to top. The tilemap's own layers take the four from `ground`.
namespace layer {
inline constexpr teserra::i16 water = 0;  ///< water rocks and the foam along the coast
inline constexpr teserra::i16 ground = 1; ///< grass, sand, cliffs, the invisible collision layer
inline constexpr teserra::i16 ring = 5;
inline constexpr teserra::i16 loot = 6;
inline constexpr teserra::i16 actor = 10; ///< characters and everything that stands, sorted by their feet
inline constexpr teserra::i16 bar = 11;
inline constexpr teserra::i16 shot = 12;
inline constexpr teserra::i16 number = 13;
inline constexpr teserra::i16 burst = 14;
inline constexpr teserra::i16 veil = 18;
} // namespace layer

/// How far below its position the feet of a character drawn at its art's size are, in world units.
inline constexpr teserra::f32 kFeet = 0.4F;

/// The island the round is played on (a world resource).
struct Island {
    teserra::ecs::Entity map{};
    /// In world units; the map's lower-left corner is the origin.
    teserra::Vec2 size{};
    /// Where the bearer starts.
    teserra::Vec2 spawn{};
    /// One cell a world unit: the sea, the ponds and whatever stands block.
    teserra::scene::NavGrid walk;
    /// The way to the bearer, rebuilt on a worker as it moves.
    std::unique_ptr<teserra::scene::AsyncFlowField> way;
    /// Where the goblins stand this frame, for keeping them apart.
    CrowdGrid crowd;
    /// The way to where the demo's bearer wanders next (--autoplay), and the seconds until it picks anew.
    teserra::scene::FlowField wander;
    teserra::Vec2 wanderTo{};
    teserra::f32 wanderSeconds = 0.0F;
};

/// Builds the island's entities in `level` and fills `island`; false if the map has no usable layers
/// (logged).
[[nodiscard]] bool buildIsland(teserra::scene::Scene& level, const Art& art, Island& island);

/// The middle of the box under the feet of a character at `position` (`feet` below it): where it is on the
/// ground.
[[nodiscard]] teserra::Vec2 footing(teserra::Vec2 position, teserra::f32 feet) noexcept;

/// Moves a character at `position` by `delta`: its feet, `feet` below it and `width` wide (below a cell),
/// stop at what blocks, slide along it and round corners. Returns where it ends up.
[[nodiscard]] teserra::Vec2 walk(const teserra::scene::TilemapQuery& query,
                                 const teserra::scene::TilemapLayer& collision, teserra::Vec2 position,
                                 teserra::Vec2 delta, teserra::f32 width, teserra::f32 feet);

/// Whether the cell under an arrow at `position` holds something it hits (the sea does not stop arrows).
[[nodiscard]] bool stopsArrows(const teserra::scene::TilemapLayer& collision,
                               teserra::Vec2 position) noexcept;

/// Whether the feet of a character at `position` are on free ground, with their box grown by `slack` on
/// every side. Spawn with a positive slack: walk() only stops a character that is not already in a wall, so
/// one that starts a hair inside could walk on through.
[[nodiscard]] bool canStand(const Island& island, teserra::Vec2 position, teserra::f32 width,
                            teserra::f32 feet, teserra::f32 slack) noexcept;

} // namespace lantern

TESERRA_COMPONENT(lantern::Island, "LanternIsland");
