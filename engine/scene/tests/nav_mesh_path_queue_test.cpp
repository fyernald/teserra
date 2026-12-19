// Path searches on a navigation mesh on the job system (part of #586): a NavMeshPathQueue gives each search
// the way a NavMeshPathFinder would, keeps the results until the next update() and holds the mesh a batch
// started on.

#include <teserra/scene/nav_mesh_path_queue.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/core/random.hpp>
#include <teserra/scene/flow_field.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// A wall down the middle of a 12 x 12 grid with a gap at y = 9.
std::shared_ptr<const NavMesh> wallWithGap(bool closed = false) {
    NavGrid grid(12, 12);
    for (i32 y = 0; y < 12; ++y) {
        if (y != 9 || closed) {
            grid.setBlocked({6, y});
        }
    }
    return std::make_shared<const NavMesh>(NavMesh::fromGrid(grid));
}

} // namespace

TEST_CASE("NavMeshPathQueue: without workers a search is ready after the update that runs it",
          "[scene][path][navmesh]") {
    const std::shared_ptr<const NavMesh> mesh = wallWithGap();
    NavMeshPathQueue queue;
    CHECK(queue.result({}).status == PathQueryStatus::Expired);

    const PathTicket ticket = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    CHECK(queue.result(ticket).status == PathQueryStatus::Pending);
    CHECK(queue.pending() == 1);

    queue.update(mesh, nullptr);
    const PathResult way = queue.result(ticket);
    REQUIRE(way.status == PathQueryStatus::Found);
    CHECK(queue.pending() == 0);
    CHECK(queue.finished() == 1);

    NavMeshPathFinder finder;
    std::vector<Vec2> expected;
    REQUIRE(finder.find(*mesh, {2.5F, 2.5F}, {9.5F, 2.5F}, expected));
    CHECK(std::vector<Vec2>(way.waypoints.begin(), way.waypoints.end()) == expected);

    queue.update(mesh, nullptr);
    CHECK(queue.result(ticket).status == PathQueryStatus::Expired);
}

TEST_CASE("NavMeshPathQueue: a way that does not exist is NotFound, and a batch takes at most maxBatch",
          "[scene][path][navmesh]") {
    NavMeshPathQueue queue({.maxBatch = 2});
    const std::shared_ptr<const NavMesh> closed = wallWithGap(true);
    std::vector<PathTicket> tickets;
    tickets.reserve(3);
    for (i32 i = 0; i < 3; ++i) {
        tickets.push_back(queue.request({2.5F, 0.5F + static_cast<f32>(i)}, {9.5F, 2.5F}));
    }
    queue.update(closed, nullptr);
    CHECK(queue.result(tickets[0]).status == PathQueryStatus::NotFound);
    CHECK(queue.result(tickets[0]).waypoints.empty());
    CHECK(queue.result(tickets[1]).status == PathQueryStatus::NotFound);
    CHECK(queue.result(tickets[2]).status == PathQueryStatus::Pending);
    CHECK(queue.pending() == 1);
    queue.update(closed, nullptr);
    CHECK(queue.result(tickets[2]).status == PathQueryStatus::NotFound);
}

TEST_CASE("NavMeshPathQueue: searches on the workers match a NavMeshPathFinder's on random grids",
          "[scene][path][navmesh]") {
    JobSystem jobs({.workerThreads = 3});
    NavMeshPathQueue queue;
    NavMeshPathFinder reference;
    std::vector<Vec2> expected;
    usize found = 0;
    for (u64 seed = 1; seed <= 6; ++seed) {
        Random random{seed};
        NavGrid grid(32, 24);
        for (i32 y = 0; y < 24; ++y) {
            for (i32 x = 0; x < 32; ++x) {
                grid.setBlocked({x, y}, random.chance(0.25F));
            }
        }
        const auto mesh = std::make_shared<const NavMesh>(NavMesh::fromGrid(grid));
        struct Asked {
            Vec2 from{0.0F};
            Vec2 to{0.0F};
            PathTicket ticket{};
        };
        std::vector<Asked> asked;
        asked.reserve(40);
        for (usize i = 0; i < 40; ++i) {
            const Vec2 from = grid.centerOf({random.range(0, 31), random.range(0, 23)});
            const Vec2 to = grid.centerOf({random.range(0, 31), random.range(0, 23)});
            asked.push_back({.from = from, .to = to, .ticket = queue.request(from, to)});
        }
        queue.update(mesh, &jobs);
        queue.wait();
        for (const Asked& one : asked) {
            CAPTURE(seed, one.from.x, one.from.y, one.to.x, one.to.y);
            const PathResult way = queue.result(one.ticket);
            const bool exists = reference.find(*mesh, one.from, one.to, expected);
            REQUIRE((way.status == PathQueryStatus::Found) == exists);
            if (exists) {
                ++found;
                CHECK(std::vector<Vec2>(way.waypoints.begin(), way.waypoints.end()) == expected);
            }
        }
        queue.update(mesh, &jobs); // expires this round
    }
    CHECK(found > 100);
}

TEST_CASE("NavMeshPathQueue: a batch keeps the mesh it started on while another is passed",
          "[scene][path][navmesh]") {
    JobSystem jobs({.workerThreads = 2});
    NavMeshPathQueue queue;
    std::shared_ptr<const NavMesh> open = wallWithGap();
    const PathTicket first = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    queue.update(open, &jobs); // starts a batch on the open mesh
    open.reset();              // the game lets go of it: the queue's hold keeps it alive
    const PathTicket second = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    const std::shared_ptr<const NavMesh> closed = wallWithGap(true);
    queue.update(closed, &jobs); // a batch is under way or done; this one starts after it
    queue.wait();
    CHECK(queue.result(first).status == PathQueryStatus::Found); // searched on the open mesh
    if (queue.result(second).status == PathQueryStatus::Pending) {
        queue.update(closed, &jobs); // the first batch was still under way: the second starts now
        queue.wait();
    }
    CHECK(queue.result(second).status == PathQueryStatus::NotFound); // searched on the closed mesh
}
