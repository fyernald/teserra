#pragma once

// The island: assets/maps/arena.tmj as a tilemap with its foam, water rocks, trees and buildings, what can be
// walked on it, and the flow field the goblins follow to the bearer.

#include <teserra/scene/crowd.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/teserra.hpp>

#include "art.hpp"

#include <algorithm>
#include <memory>
#include <vector>

namespace lantern {

/// Sprite layers, bottom to top. The tilemap's own layers take the four from `ground`.
namespace layer {
inline constexpr teserra::i16 kWater = 0;  ///< water rocks and the foam along the coast
inline constexpr teserra::i16 kGround = 1; ///< grass, sand, cliffs, the invisible collision layer
inline constexpr teserra::i16 kRing = 5;
inline constexpr teserra::i16 kLoot = 6;
inline constexpr teserra::i16 kActor = 10; ///< characters and everything that stands, sorted by their feet
inline constexpr teserra::i16 kBar = 11;
inline constexpr teserra::i16 kShot = 12;
inline constexpr teserra::i16 kNumber = 13;
inline constexpr teserra::i16 kBurst = 14;
inline constexpr teserra::i16 kCloud = 15; ///< cloud shadows over what is lit
inline constexpr teserra::i16 kFog = 16;
inline constexpr teserra::i16 kMarker = 17;
inline constexpr teserra::i16 kVeil = 18;
} // namespace layer

/// How far below its position the feet of a character drawn at its art's size are, in world units.
inline constexpr teserra::f32 kFeet = 0.4F;
/// How wide the bearer stands on the ground.
inline constexpr teserra::f32 kBearerWidth = 0.6F;

/// A tree stands still until something brushes past its trunk.
struct Tree {
    teserra::Vec2 trunk{};
    bool touched = false;  ///< something is at the trunk this frame
    bool occupied = false; ///< something was there last frame, so staying does not shake it again
};

/// A tree's falling leaves: its emitter, which only runs while the camera is near.
struct Leaves {};

/// Where a goblin wants to go this frame, and where the crowd lets it.
struct Wish {
    teserra::Vec2 desired{};
    teserra::Vec2 heading{};
    /// Out of the way of the goblins it overlaps.
    teserra::Vec2 push{};
    bool moving = false;
};

/// The island the round is played on (a world resource).
struct Island {
    teserra::ecs::Entity map{};
    /// In world units; the map's lower-left corner is the origin.
    teserra::Vec2 size{};
    /// Where the bearer starts.
    teserra::Vec2 spawn{};
    /// One cell a world unit: the sea, the ponds and whatever stands block.
    teserra::scene::NavGrid walk;
    /// The cells a trail wall stands on now (#496): blocked above and in the collision layer, for goblins.
    std::vector<teserra::IVec2> raised;
    /// The way to the bearer, rebuilt on a worker as it moves.
    std::unique_ptr<teserra::scene::AsyncFlowField> way;
    /// Where the goblins stand this frame, for keeping them apart and moving them as a crowd.
    teserra::scene::CrowdGrid crowd;
    std::vector<Wish> wishes;
    /// Seconds until the cells the crowd fills are priced again.
    teserra::f32 congestionSeconds = 0.0F;
    /// The tree whose trunk fills each cell, row by row, or null: what to shake when something brushes past.
    std::vector<teserra::ecs::Entity> trees;
    /// The way to where the demo's bearer wanders next (--autoplay), and the seconds until it picks anew.
    std::unique_ptr<teserra::scene::AsyncFlowField> wander;
    teserra::Vec2 wanderTo{};
    teserra::f32 wanderSeconds = 0.0F;

    [[nodiscard]] bool isRaised(teserra::IVec2 cell) const noexcept {
        return std::ranges::find(raised, cell) != raised.end();
    }

    [[nodiscard]] teserra::ecs::Entity treeAt(teserra::IVec2 cell) const noexcept {
        if (!walk.contains(cell)) {
            return {};
        }
        return trees[(static_cast<teserra::usize>(cell.y) * walk.width()) +
                     static_cast<teserra::usize>(cell.x)];
    }
};

/// Builds the island's entities in `level` and fills `island`; false if the map has no usable layers
/// (logged).
[[nodiscard]] bool buildIsland(teserra::scene::Scene& level, const Art& art, Island& island);

/// The middle of the box under the feet of a character at `position` (`feet` below it): where it is on the
/// ground.
[[nodiscard]] teserra::Vec2 footing(teserra::Vec2 position, teserra::f32 feet) noexcept;

/// The tile a trail wall puts in the collision layer: a blank one of the atlas.
inline constexpr teserra::scene::TileId kRaisedTile = 40;

/// Moves a character at `position` by `delta`: its feet, `feet` below it and `width` wide (below a cell),
/// stop at what blocks, slide along it and round corners. `overWalls` passes the trail wall, as the bearer's
/// side does. Returns where it ends up.
[[nodiscard]] teserra::Vec2 walk(const teserra::scene::TilemapQuery& query,
                                 const teserra::scene::TilemapLayer& collision, teserra::Vec2 position,
                                 teserra::Vec2 delta, teserra::f32 width, teserra::f32 feet,
                                 bool overWalls = false);

/// Where a character stands after being pushed out of what blocks its feet, by the shortest way; the same
/// place if it is free. For a wall that rose around it.
[[nodiscard]] teserra::Vec2 pushedOut(const teserra::scene::TilemapQuery& query,
                                      const teserra::scene::TilemapLayer& collision, teserra::Vec2 position,
                                      teserra::f32 width, teserra::f32 feet);

/// Whether the feet of a character at `position` are on free ground, with their box grown by `slack` on
/// every side. Spawn with a positive slack: walk() only stops a character that is not already in a wall, so
/// one that starts a hair inside could walk on through.
[[nodiscard]] bool canStand(const Island& island, teserra::Vec2 position, teserra::f32 width,
                            teserra::f32 feet, teserra::f32 slack, bool overWalls = false) noexcept;

} // namespace lantern

TESERRA_COMPONENT(lantern::Island, "LanternIsland");
TESERRA_COMPONENT(lantern::Tree, "LanternTree");
