#pragma once

// An agent's way to its own target (docs/architecture/ecs.md#path-following, part of #586): a PathFollower
// keeps a PathFinder's waypoints, searches again when the target moves, the grid changes or the agent is
// pushed off its way, and turns the way into the velocity the agent wants this frame. It steers and does not
// move: mix the velocity with avoidance (CrowdGrid::steer()) and move by it (moveAgainstTiles()).
//
//   PathFollower follower;                                   // one per agent, in a component of the game
//   follower.setTarget(playerPosition);                      // every frame for a target that moves
//   const Vec2 velocity = follower.update(finder, grid, position, 3.0F, dt);
//   position += velocity * dt;

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/path_finder.hpp>

#include <span>
#include <vector>

namespace teserra::scene {

/// How a PathFollower follows. Distances are in world units.
struct PathFollowParams {
    /// How near a waypoint the agent comes before it heads for the next one.
    f32 waypointRadius = 0.25F;
    /// How near the end of the way the agent stops: the follower is Arrived there.
    f32 arriveRadius = 0.05F;
    /// Within this distance of the end the agent slows down in proportion; 0 keeps full speed to the end.
    f32 slowRadius = 0.0F;
    /// The target may move this far from where the way was searched to before the follower searches again.
    f32 repathDistance = 0.5F;
    /// The shortest time in seconds between two searches for a target that moves or an agent pushed off its
    /// way, so a chase does not search every frame. A new target from setTarget() after stop() or a change
    /// of the grid searches at once.
    f32 repathInterval = 0.25F;
    /// Searches again when the next waypoint is out of sight (lineOfSight()), as after a push by avoidance.
    bool keepInSight = true;
    /// The options of each search.
    PathOptions path{};
};

/// Where a PathFollower is.
enum class PathStatus : u8 {
    /// No target: stopped, or never given one.
    Idle,
    /// On its way.
    Following,
    /// At the end of its way, until the target moves away.
    Arrived,
    /// The last search found no way. It searches again when the grid changes or the target moves.
    Unreachable,
};

/// The way of one agent to its target over a NavGrid. Keeps its waypoints between frames, so following a
/// way allocates nothing after the first search (PathFinder's rule). Plain data and a PathFinder to search
/// with: one per agent, updated from one thread at a time.
class PathFollower {
public:
    PathFollower() = default;
    /// A follower with `params`, without a target.
    explicit PathFollower(const PathFollowParams& params)
        : m_params(params) {}

    /// Where to go. A new target after stop() (or the first) is searched at the next update(); one that only
    /// moves is searched again by repathDistance and repathInterval.
    void setTarget(Vec2 target) noexcept;
    /// Forgets the target and the way: Idle, and update() returns no velocity.
    void stop() noexcept;

    /// Searches when needed, moves on past the waypoints within waypointRadius of `position`, and returns the
    /// velocity toward the next waypoint at `speed`: slowed within slowRadius of the end, and no faster than
    /// reaches the end within `deltaSeconds`, so the agent does not overshoot it. Zero when Idle, Arrived or
    /// Unreachable.
    Vec2 update(PathFinder& finder, const NavGrid& grid, Vec2 position, f32 speed, f32 deltaSeconds);

    /// Where the follower is: Idle, Following, Arrived or Unreachable.
    [[nodiscard]] PathStatus status() const noexcept { return m_status; }
    /// The target given to setTarget(); meaningless while Idle.
    [[nodiscard]] Vec2 target() const noexcept { return m_target; }
    /// Every waypoint of the current way, the end of the way last; empty without one.
    [[nodiscard]] std::span<const Vec2> waypoints() const noexcept { return m_waypoints; }
    /// The waypoints still ahead, the one the agent heads for first.
    [[nodiscard]] std::span<const Vec2> remaining() const noexcept {
        return std::span<const Vec2>{m_waypoints}.subspan(m_next);
    }
    /// How many searches this follower made: to watch what a chase costs.
    [[nodiscard]] u32 searchCount() const noexcept { return m_searches; }
    /// How it follows, as given to the constructor.
    [[nodiscard]] const PathFollowParams& params() const noexcept { return m_params; }

private:
    // Whether update() at `position` must search before it steers.
    [[nodiscard]] bool needsSearch(const NavGrid& grid, Vec2 position) const;
    void search(PathFinder& finder, const NavGrid& grid, Vec2 position);

    PathFollowParams m_params;
    std::vector<Vec2> m_waypoints;
    usize m_next = 0;
    Vec2 m_target{0.0F};
    // The target and the grid revision of the last search, and the seconds since it.
    Vec2 m_searchedTarget{0.0F};
    u64 m_searchedRevision = 0;
    f32 m_sinceSearch = 0.0F;
    u32 m_searches = 0;
    PathStatus m_status = PathStatus::Idle;
    // A target from setTarget() that no search has seen yet.
    bool m_newTarget = false;
};

} // namespace teserra::scene
