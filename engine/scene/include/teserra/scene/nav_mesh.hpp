#pragma once

// Navigation meshes (docs/architecture/ecs.md#navigation-meshes, ADR-0042, part of #586): the floor an
// agent's center can walk on as convex polygons joined by portals, and a search that walks from polygon to
// polygon and pulls the way tight around the corners. Where a NavGrid's way runs from cell to cell, a mesh's
// way has a waypoint only at a corner the agent turns at, and costs a search over a few polygons instead of
// many cells. The agent's radius is part of the mesh: build it with the walls grown by the radius, one mesh
// for each size of agent, and any way on it keeps that far from the walls. Build a mesh from a NavGrid (a
// tilemap's walls) or from polygons (a level drawn as shapes); rebuild it when the walls change.
//
//   const NavMesh mesh = NavMesh::fromGrid(navGridFromTiles(map, *map.findLayer("walls"), {0, 0}, {96, 64}),
//                                          {.agentRadius = 0.4F});
//   NavMeshPathFinder finder;                                 // one per system or thread: it keeps its
//   buffers std::vector<Vec2> way; if (finder.find(mesh, position, target, way)) {
//       // walk to way[0], then way[1], ...; the last one is the target
//   }

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>

#include <optional>
#include <span>
#include <vector>

namespace teserra::scene {

/// The way from a polygon of a NavMesh into a neighbor: the part of the edge they share. `left` and `right`
/// are its ends as seen from inside the polygon, looking out through it.
struct NavMeshPortal {
    /// The polygon on the other side.
    u32 neighbor = 0;
    /// The portal's end on the left, looking out of the polygon through it.
    Vec2 left{0.0F};
    /// The portal's end on the right, looking out of the polygon through it.
    Vec2 right{0.0F};
};

/// A convex polygon of a NavMesh: where its corners and portals are in the mesh's lists, its center (the
/// mean of its corners) and its bounding box.
struct NavMeshPolygon {
    /// The index of its first corner in the mesh's corners.
    u32 firstVertex = 0;
    /// How many corners it has.
    u32 vertexCount = 0;
    /// The index of its first portal in the mesh's portals.
    u32 firstPortal = 0;
    /// How many portals it has.
    u32 portalCount = 0;
    /// The mean of its corners.
    Vec2 center{0.0F};
    /// The low corner of its bounding box.
    Vec2 min{0.0F};
    /// The high corner of its bounding box.
    Vec2 max{0.0F};
};

/// A point on a NavMesh and the polygon it is in.
struct NavMeshPoint {
    /// Where the point is, in world units.
    Vec2 position{0.0F};
    /// The index of the polygon it is in.
    u32 polygon = 0;
};

/// How a NavMesh is built.
struct NavMeshBuild {
    /// The radius of the agents that walk it, in world units: the walls grow by it, so the mesh holds the
    /// places an agent's center can be and every way on it keeps this far from the walls. 0 is a point.
    f32 agentRadius = 0.0F;
};

/// The floor of a level that an agent's center can walk on, as convex polygons, their corners
/// counterclockwise, joined by portals. Built once and then only read, so any number of threads may search
/// it at once. Plain data: copy or move it.
class NavMesh {
public:
    /// An empty mesh: nothing is walkable.
    NavMesh() = default;

    /// The free cells of `grid`, less the band of `build.agentRadius` along every blocked cell and the
    /// grid's border, as rectangles: each row of the floor is joined with the rows above it while they are
    /// free over the same span, so open floor becomes a few large rectangles. The walls grow as squares, so
    /// a way keeps the radius from a wall's side and a little more from its corner. Portals join rectangles
    /// that share part of an edge; two that touch only at a corner are not joined. The extra costs of the
    /// cells are not kept. In the grid's world space (its origin and cell size).
    [[nodiscard]] static NavMesh fromGrid(const NavGrid& grid, const NavMeshBuild& build = {});

    /// The area inside `outline` and outside every one of `holes`, less the band of `build.agentRadius`
    /// along each of them, split into convex polygons: the holes are joined to the outline by bridges, the
    /// result is cut into triangles by ear clipping, and triangles are merged where the result stays convex.
    /// The walls move out by the radius with mitred corners, or squared ones where a corner is sharper than a
    /// right angle. Either winding is accepted. The outline and the holes must be simple polygons, the holes
    /// inside the outline and apart from each other. Fails (InvalidArgument) for an outline or a hole of
    /// fewer than 3 points or with no area, when the radius closes the shape (the grown walls cross or
    /// meet), and when the shape cannot be cut, as when it crosses itself.
    [[nodiscard]] static Result<NavMesh> fromPolygons(std::span<const Vec2> outline,
                                                      std::span<const std::vector<Vec2>> holes = {},
                                                      const NavMeshBuild& build = {});

    /// Whether the mesh has no polygons, so nothing is walkable.
    [[nodiscard]] bool empty() const noexcept { return m_polygons.empty(); }
    /// How many polygons the mesh has.
    [[nodiscard]] u32 polygonCount() const noexcept { return static_cast<u32>(m_polygons.size()); }
    /// Polygon `index`, below polygonCount().
    [[nodiscard]] const NavMeshPolygon& polygon(u32 index) const noexcept { return m_polygons[index]; }
    /// The corners of polygon `index`, counterclockwise. A corner may lie on a straight side, where a portal
    /// begins or ends.
    [[nodiscard]] std::span<const Vec2> vertices(u32 index) const noexcept;
    /// The portals of polygon `index` to its neighbors.
    [[nodiscard]] std::span<const NavMeshPortal> portals(u32 index) const noexcept;
    /// The low corner of the box around every polygon.
    [[nodiscard]] Vec2 min() const noexcept { return m_min; }
    /// The high corner of the box around every polygon.
    [[nodiscard]] Vec2 max() const noexcept { return m_max; }

    /// The polygon that holds `point` (on an edge counts as inside); nothing outside the mesh. Looks only at
    /// the polygons whose boxes overlap the point's bucket.
    [[nodiscard]] std::optional<u32> polygonAt(Vec2 point) const;
    /// The point of the mesh nearest to `point`: `point` itself when it is inside. Nothing for an empty mesh.
    /// A point outside looks at every polygon.
    [[nodiscard]] std::optional<NavMeshPoint> nearest(Vec2 point) const;

private:
    // Adds a polygon of the corners pushed to m_vertices from `firstVertex` on, with a portal to
    // `neighbors[i]` over the edge from corner i to the next wherever that is a polygon's index.
    void addPolygon(u32 firstVertex, std::span<const u32> neighbors);
    // Works out the polygons' centers and boxes, the mesh's box and the buckets, once the lists are filled.
    void finish();

    std::vector<Vec2> m_vertices;
    std::vector<NavMeshPolygon> m_polygons;
    std::vector<NavMeshPortal> m_portals;
    Vec2 m_min{0.0F};
    Vec2 m_max{0.0F};
    // A grid of square buckets over the box, each listing the polygons whose boxes overlap it:
    // m_bucketPolygons[m_bucketStart[b] .. m_bucketStart[b + 1]).
    f32 m_bucketSize = 1.0F;
    u32 m_bucketsX = 0;
    u32 m_bucketsY = 0;
    std::vector<u32> m_bucketStart;
    std::vector<u32> m_bucketPolygons;
};

/// Whether the straight line from `from` to `to` stays on `mesh`, so an agent can walk it: `from` is on the
/// mesh, and the line passes from polygon to polygon through their portals up to `to`. False from a point
/// off the mesh or to one off it, and for a line that crosses a wall. The mesh's own radius already keeps
/// the line clear of the walls; this does not widen it. Looks at the polygons along the line only.
[[nodiscard]] bool lineOfSight(const NavMesh& mesh, Vec2 from, Vec2 to);

/// What NavMeshPathFinder::find() may do.
struct NavMeshPathOptions {
    /// Gives up after expanding this many polygons; 0 is no limit.
    usize maxExpanded = 0;
};

/// An A* search over the polygons of a NavMesh, then the funnel algorithm along the polygons found, which
/// keeps a waypoint only where the way must turn. Reuses its memory: after the first search on a mesh,
/// searches on a mesh of as many polygons allocate nothing (the waypoints vector aside, which keeps its
/// capacity too). Not thread safe; use one per thread.
class NavMeshPathFinder {
public:
    /// Searches a way over `mesh` from `from` to `to` and writes its waypoints to `waypoints` (cleared
    /// first): the corners to walk to, in order, without the start, ending at `to`. A point off the mesh, as
    /// in a wall or nearer to one than the mesh's agent radius, is first moved to the nearest point of the
    /// mesh, so the way may end short of `to`. The search goes from polygon to polygon through the points
    /// where a straight line for the goal crosses each portal, so of two ways of nearly the same length it
    /// may take the longer one; the funnel then makes the way it took as short as it can be. Returns false,
    /// with no waypoints, for an empty mesh, when no way exists, or when `options.maxExpanded` ran out. Both
    /// points in one polygon give `to` alone.
    bool find(const NavMesh& mesh, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints,
              const NavMeshPathOptions& options = {});

    /// The polygons the last way found goes through, from the start's to the goal's.
    [[nodiscard]] std::span<const u32> corridor() const noexcept { return m_corridor; }
    /// How many polygons the last search expanded.
    [[nodiscard]] usize lastExpanded() const noexcept { return m_lastExpanded; }

private:
    struct Open {
        f32 estimate = 0.0F; // the length so far plus the straight distance to the goal
        u32 polygon = 0;
        f32 length = 0.0F; // the length so far when it was pushed; stale if the polygon got shorter since
    };
    struct Node {
        f32 length = 0.0F;    // the way's length to `at`
        Vec2 at{0.0F};        // where the way entered the polygon: a point of a portal, or the start
        u32 parent = 0;       // the polygon it came from
        u32 parentPortal = 0; // the index in the parent's portals of the one it came through
        u32 stamp = 0;        // the search that set this node; older is unvisited
        bool closed = false;
    };

    // Pulls the way through the portals of m_corridor tight, from `from` to `to`, into `waypoints`.
    void pullTight(const NavMesh& mesh, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints);

    std::vector<Node> m_nodes;
    std::vector<Open> m_open;
    std::vector<u32> m_corridor;
    std::vector<NavMeshPortal> m_funnel;
    u32 m_stamp = 0;
    usize m_lastExpanded = 0;
};

} // namespace teserra::scene
