#include <teserra/scene/path_follower.hpp>

#include <algorithm>

namespace teserra::scene {

namespace {

// What a follower compares to know that its map changed: a grid's revision; a mesh never changes.
u64 revisionOf(const NavGrid& grid) noexcept {
    return grid.revision();
}

u64 revisionOf(const NavMesh& /*mesh*/) noexcept {
    return 0;
}

// Whether the agent at `position` has lost sight of `waypoint`, the end of the stretch of its way that
// starts at `wayFrom`. Over a grid that is lineOfSight(). Over a mesh an agent within `tolerance` of the
// stretch keeps its way, though it may stand off the mesh or see the waypoint across a wall's band: it is
// cutting a corner by the follower's waypointRadius. Further off, it needs a place on the mesh with a line
// to the waypoint.
bool outOfSight(const NavGrid& grid, Vec2 position, Vec2 /*wayFrom*/, Vec2 waypoint, f32 /*tolerance*/) {
    return !lineOfSight(grid, position, waypoint);
}

bool outOfSight(const NavMesh& mesh, Vec2 position, Vec2 wayFrom, Vec2 waypoint, f32 tolerance) {
    const Vec2 stretch = waypoint - wayFrom;
    const f32 lengthSquared = math::dot(stretch, stretch);
    const f32 along = lengthSquared > 0.0F
                          ? std::clamp(math::dot(position - wayFrom, stretch) / lengthSquared, 0.0F, 1.0F)
                          : 0.0F;
    if (math::length(position - (wayFrom + (stretch * along))) <= tolerance) {
        return false;
    }
    return !mesh.polygonAt(position) || !lineOfSight(mesh, position, waypoint);
}

} // namespace

void PathFollower::setTarget(Vec2 target) noexcept {
    m_target = target;
    if (m_status == PathStatus::Idle) {
        m_status = PathStatus::Following;
        m_newTarget = true;
    }
}

void PathFollower::stop() noexcept {
    m_status = PathStatus::Idle;
    m_waypoints.clear();
    m_next = 0;
    m_newTarget = false;
    m_ticket = {}; // a search under way expires unread
}

void PathFollower::repath() noexcept {
    if (m_status != PathStatus::Idle) {
        m_newTarget = true;
    }
}

Vec2 PathFollower::update(PathFinder& finder, const NavGrid& grid, Vec2 position, f32 speed,
                          f32 deltaSeconds) {
    return updateWith(finder, grid, m_params.path, position, speed, deltaSeconds);
}

Vec2 PathFollower::update(PathQueue& queue, const NavGrid& grid, Vec2 position, f32 speed, f32 deltaSeconds) {
    return updateQueued(queue, grid, m_params.path, position, speed, deltaSeconds);
}

Vec2 PathFollower::update(NavMeshPathFinder& finder, const NavMesh& mesh, Vec2 position, f32 speed,
                          f32 deltaSeconds) {
    return updateWith(finder, mesh, m_params.meshPath, position, speed, deltaSeconds);
}

Vec2 PathFollower::update(NavMeshPathQueue& queue, const NavMesh& mesh, Vec2 position, f32 speed,
                          f32 deltaSeconds) {
    return updateQueued(queue, mesh, m_params.meshPath, position, speed, deltaSeconds);
}

template <typename Finder, typename Map, typename Options>
Vec2 PathFollower::updateWith(Finder& finder, const Map& map, const Options& options, Vec2 position,
                              f32 speed, f32 deltaSeconds) {
    m_sinceSearch += deltaSeconds;
    if (needsSearch(map, position)) {
        startSearch(map, position);
        takeWay(finder.find(map, position, m_target, m_waypoints, options));
    }
    return steer(position, speed, deltaSeconds);
}

template <typename Queue, typename Map, typename Options>
Vec2 PathFollower::updateQueued(Queue& queue, const Map& map, const Options& options, Vec2 position,
                                f32 speed, f32 deltaSeconds) {
    m_sinceSearch += deltaSeconds;
    if (searching()) {
        const PathResult result = queue.result(m_ticket);
        switch (result.status) {
            case PathQueryStatus::Pending:
                break;
            case PathQueryStatus::Found:
                m_waypoints.assign(result.waypoints.begin(), result.waypoints.end());
                m_ticket = {};
                takeWay(true);
                break;
            case PathQueryStatus::NotFound:
                m_waypoints.clear();
                m_ticket = {};
                takeWay(false);
                break;
            case PathQueryStatus::Expired:
                m_ticket = {};
                m_newTarget = true; // ask again
                break;
        }
    }
    if (!searching() && needsSearch(map, position)) {
        startSearch(map, position);
        m_ticket = queue.request(position, m_target, options);
    }
    return steer(position, speed, deltaSeconds);
}

Vec2 PathFollower::steer(Vec2 position, f32 speed, f32 deltaSeconds) {
    if (m_waypoints.empty()) {
        return Vec2{0.0F}; // the first search has not come back
    }
    if (m_status == PathStatus::Arrived &&
        math::length(m_waypoints.back() - position) > m_params.arriveRadius + m_params.waypointRadius) {
        // Pushed away from the end of the way: walk back to it.
        m_status = PathStatus::Following;
        m_next = m_waypoints.size() - 1;
    }
    if (m_status != PathStatus::Following) {
        return Vec2{0.0F};
    }

    const usize last = m_waypoints.size() - 1;
    while (m_next < last && math::length(m_waypoints[m_next] - position) <= m_params.waypointRadius) {
        ++m_next;
    }
    const f32 toEnd = math::length(m_waypoints[last] - position);
    if (m_next == last && toEnd <= m_params.arriveRadius) {
        m_status = PathStatus::Arrived;
        m_next = m_waypoints.size();
        return Vec2{0.0F};
    }

    const Vec2 toNext = m_waypoints[m_next] - position;
    const f32 distance = math::length(toNext);
    f32 wanted = speed;
    if (m_params.slowRadius > 0.0F && toEnd < m_params.slowRadius) {
        wanted *= toEnd / m_params.slowRadius;
    }
    if (m_next == last && deltaSeconds > 0.0F) {
        wanted = std::min(wanted, distance / deltaSeconds);
    }
    return toNext * (wanted / distance);
}

template <typename Map>
bool PathFollower::needsSearch(const Map& map, Vec2 position) const {
    if (m_status == PathStatus::Idle) {
        return false;
    }
    if (m_newTarget || revisionOf(map) != m_searchedRevision) {
        return true;
    }
    if (m_sinceSearch < m_params.repathInterval) {
        return false;
    }
    if (math::length(m_target - m_searchedTarget) > m_params.repathDistance) {
        return true;
    }
    return m_status == PathStatus::Following && m_params.keepInSight && m_next < m_waypoints.size() &&
           outOfSight(map, position, m_next > 0 ? m_waypoints[m_next - 1] : m_wayStart, m_waypoints[m_next],
                      m_params.waypointRadius);
}

template <typename Map>
void PathFollower::startSearch(const Map& map, Vec2 position) noexcept {
    ++m_searches;
    m_sinceSearch = 0.0F;
    m_searchedTarget = m_target;
    m_searchedRevision = revisionOf(map);
    m_wayStart = position;
    m_newTarget = false;
}

void PathFollower::takeWay(bool found) noexcept {
    m_next = 0;
    m_status = found ? PathStatus::Following : PathStatus::Unreachable;
}

} // namespace teserra::scene
