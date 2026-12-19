#include <teserra/scene/path_follower.hpp>

#include <algorithm>

namespace teserra::scene {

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

Vec2 PathFollower::update(PathFinder& finder, const NavGrid& grid, Vec2 position, f32 speed,
                          f32 deltaSeconds) {
    m_sinceSearch += deltaSeconds;
    if (needsSearch(grid, position)) {
        startSearch(grid);
        takeWay(finder.find(grid, position, m_target, m_waypoints, m_params.path));
    }
    return steer(position, speed, deltaSeconds);
}

Vec2 PathFollower::update(PathQueue& queue, const NavGrid& grid, Vec2 position, f32 speed, f32 deltaSeconds) {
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
    if (!searching() && needsSearch(grid, position)) {
        startSearch(grid);
        m_ticket = queue.request(position, m_target, m_params.path);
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

bool PathFollower::needsSearch(const NavGrid& grid, Vec2 position) const {
    if (m_status == PathStatus::Idle) {
        return false;
    }
    if (m_newTarget || grid.revision() != m_searchedRevision) {
        return true;
    }
    if (m_sinceSearch < m_params.repathInterval) {
        return false;
    }
    if (math::length(m_target - m_searchedTarget) > m_params.repathDistance) {
        return true;
    }
    return m_status == PathStatus::Following && m_params.keepInSight && m_next < m_waypoints.size() &&
           !lineOfSight(grid, position, m_waypoints[m_next]);
}

void PathFollower::startSearch(const NavGrid& grid) noexcept {
    ++m_searches;
    m_sinceSearch = 0.0F;
    m_searchedTarget = m_target;
    m_searchedRevision = grid.revision();
    m_newTarget = false;
}

void PathFollower::takeWay(bool found) noexcept {
    m_next = 0;
    m_status = found ? PathStatus::Following : PathStatus::Unreachable;
}

} // namespace teserra::scene
