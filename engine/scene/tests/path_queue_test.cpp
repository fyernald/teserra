// Path searches on the job system (part of #586): a PathQueue runs the searches asked for in a frame as one
// batch on the workers, gives each the way a PathFinder of its own would, keeps the results until the next
// update() and allocates nothing in a steady frame. A PathFollower that searches through it keeps walking.

#include <teserra/scene/path_queue.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/core/random.hpp>
#include <teserra/scene/path_follower.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr f32 kDelta = 1.0F / 60.0F;

// A wall down the middle of a 12 x 12 grid with a gap at y = 9.
NavGrid wallWithGap() {
    NavGrid grid(12, 12);
    for (i32 y = 0; y < 12; ++y) {
        if (y != 9) {
            grid.setBlocked({6, y});
        }
    }
    return grid;
}

// A 32 x 24 maze of random walls and costs.
NavGrid randomMaze(Random& random) {
    NavGrid grid(32, 24);
    for (i32 y = 0; y < 24; ++y) {
        for (i32 x = 0; x < 32; ++x) {
            grid.setBlocked({x, y}, random.chance(0.25F));
            if (random.chance(0.2F)) {
                grid.setExtraCost({x, y}, static_cast<u8>(random.range(1, 40)));
            }
        }
    }
    return grid;
}

struct Asked {
    Vec2 from{0.0F};
    Vec2 to{0.0F};
    PathTicket ticket{};
};

} // namespace

TEST_CASE("PathQueue: without workers a search is ready after the update that runs it", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    CHECK(queue.result({}).status == PathQueryStatus::Expired);

    const PathTicket ticket = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    CHECK(queue.result(ticket).status == PathQueryStatus::Pending);
    CHECK(queue.pending() == 1);

    queue.update(grid, nullptr);
    const PathResult way = queue.result(ticket);
    REQUIRE(way.status == PathQueryStatus::Found);
    CHECK(queue.pending() == 0);
    CHECK(queue.finished() == 1);
    CHECK(way.revision == grid.revision());

    PathFinder finder;
    std::vector<Vec2> expected;
    REQUIRE(finder.find(grid, {2.5F, 2.5F}, {9.5F, 2.5F}, expected));
    CHECK(std::vector<Vec2>(way.waypoints.begin(), way.waypoints.end()) == expected);
    CHECK(way.cost == finder.lastCost());

    queue.update(grid, nullptr);
    CHECK(queue.result(ticket).status == PathQueryStatus::Expired);
}

TEST_CASE("PathQueue: a way that does not exist is NotFound", "[scene][path]") {
    NavGrid grid = wallWithGap();
    grid.setBlocked({6, 9});
    PathQueue queue;
    const PathTicket ticket = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    queue.update(grid, nullptr);
    const PathResult way = queue.result(ticket);
    CHECK(way.status == PathQueryStatus::NotFound);
    CHECK(way.waypoints.empty());
}

TEST_CASE("PathQueue: a batch takes at most maxBatch searches, in the order they were asked for",
          "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathQueue queue({.maxBatch = 2});
    std::vector<PathTicket> tickets;
    tickets.reserve(5);
    for (i32 i = 0; i < 5; ++i) {
        tickets.push_back(queue.request({2.5F, 0.5F + static_cast<f32>(i)}, {9.5F, 2.5F}));
    }
    queue.update(grid, nullptr);
    CHECK(queue.lastBatchSize() == 2);
    CHECK(queue.pending() == 3);
    CHECK(queue.result(tickets[0]).status == PathQueryStatus::Found);
    CHECK(queue.result(tickets[1]).status == PathQueryStatus::Found);
    CHECK(queue.result(tickets[2]).status == PathQueryStatus::Pending);

    queue.update(grid, nullptr);
    CHECK(queue.result(tickets[0]).status == PathQueryStatus::Expired);
    CHECK(queue.result(tickets[2]).status == PathQueryStatus::Found);
    CHECK(queue.result(tickets[3]).status == PathQueryStatus::Found);
    CHECK(queue.result(tickets[4]).status == PathQueryStatus::Pending);

    queue.update(grid, nullptr);
    CHECK(queue.result(tickets[4]).status == PathQueryStatus::Found);
    CHECK(queue.pending() == 0);
    CHECK(queue.finished() == 5);
}

TEST_CASE("PathQueue: searches on the workers match a PathFinder's on random mazes", "[scene][path]") {
    JobSystem jobs({.workerThreads = 3});
    PathQueue queue;
    PathFinder reference;
    std::vector<Vec2> expected;
    usize found = 0;
    for (u64 seed = 1; seed <= 10; ++seed) {
        Random random{seed};
        const NavGrid grid = randomMaze(random);
        std::vector<Asked> asked;
        asked.reserve(60);
        for (usize i = 0; i < 60; ++i) {
            const Vec2 from = grid.centerOf({random.range(0, 31), random.range(0, 23)});
            const Vec2 to = grid.centerOf({random.range(0, 31), random.range(0, 23)});
            asked.push_back({.from = from, .to = to, .ticket = queue.request(from, to)});
        }
        queue.update(grid, &jobs);
        queue.wait();
        for (const Asked& one : asked) {
            CAPTURE(seed, one.from.x, one.from.y, one.to.x, one.to.y);
            const PathResult way = queue.result(one.ticket);
            const bool ok = reference.find(grid, one.from, one.to, expected);
            REQUIRE(way.status == (ok ? PathQueryStatus::Found : PathQueryStatus::NotFound));
            if (ok) {
                ++found;
                CHECK(way.cost == reference.lastCost());
                CHECK(std::vector<Vec2>(way.waypoints.begin(), way.waypoints.end()) == expected);
            }
        }
    }
    CHECK(found > 100); // most of the 600 searches have a way
}

TEST_CASE("PathQueue: a batch searches the grid as it was when the batch started", "[scene][path]") {
    JobSystem jobs({.workerThreads = 2});
    NavGrid grid = wallWithGap();
    const u64 before = grid.revision();
    PathQueue queue;
    const PathTicket ticket = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    queue.update(grid, &jobs);
    grid.setBlocked({6, 9}); // closes the gap while the batch may be running
    queue.wait();
    const PathResult way = queue.result(ticket);
    CHECK(way.status == PathQueryStatus::Found);
    CHECK(way.revision == before);

    // The next batch sees the closed gap.
    const PathTicket again = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    queue.update(grid, &jobs);
    queue.wait();
    CHECK(queue.result(again).status == PathQueryStatus::NotFound);
    CHECK(queue.result(again).revision == grid.revision());
}

TEST_CASE("PathQueue: searches asked for while a batch runs wait for the next one", "[scene][path]") {
    JobSystem jobs({.workerThreads = 1});
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    const PathTicket first = queue.request({2.5F, 2.5F}, {9.5F, 2.5F});
    queue.update(grid, &jobs);
    const PathTicket second = queue.request({2.5F, 3.5F}, {9.5F, 2.5F});
    queue.wait();
    CHECK(queue.result(first).status == PathQueryStatus::Found);
    CHECK(queue.result(second).status == PathQueryStatus::Pending);
    queue.update(grid, &jobs);
    queue.wait();
    CHECK(queue.result(first).status == PathQueryStatus::Expired);
    CHECK(queue.result(second).status == PathQueryStatus::Found);
}

TEST_CASE("PathQueue: a steady frame of searches allocates nothing on the asking thread", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    const auto frame = [&] {
        for (i32 i = 0; i < 8; ++i) {
            (void)queue.request({2.5F, 0.5F + static_cast<f32>(i)}, {9.5F, 2.5F + static_cast<f32>(i)});
        }
        queue.update(grid, nullptr);
    };
    // Warm-up: the slots, the lists, the finder and the waypoint vectors (which trade places between the
    // slots and the batch) grow to what the frame needs.
    for (int i = 0; i < 8; ++i) {
        frame();
    }
    const test::AllocationCounter allocations;
    frame();
    frame();
    CHECK(allocations.count() == 0);
}

TEST_CASE("PathFollower: with a PathQueue it waits for the first way and then walks it", "[scene][path]") {
    JobSystem jobs({.workerThreads = 2});
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    PathFollower follower;
    Vec2 position{2.5F, 2.5F};
    follower.setTarget({9.5F, 2.5F});

    // A frame: the agent steers by what the queue finished, then the queue starts the searches asked for.
    // The wait stands for the rest of the frame, in which the workers finish them.
    const auto frame = [&] {
        position += follower.update(queue, grid, position, 4.0F, kDelta) * kDelta;
        queue.update(grid, &jobs);
        queue.wait();
    };
    // The frame that asks stands still: the search comes back in the next one.
    frame();
    CHECK(position == Vec2{2.5F, 2.5F});
    CHECK(follower.searching());
    for (usize i = 0; i < 600 && follower.status() != PathStatus::Arrived; ++i) {
        frame();
        REQUIRE_FALSE(grid.blocked(grid.cellAt(position)));
    }
    CHECK(follower.status() == PathStatus::Arrived);
    CHECK(math::length(position - Vec2{9.5F, 2.5F}) <= follower.params().arriveRadius);
    CHECK(follower.searchCount() == 1);
    CHECK_FALSE(follower.searching());
}

TEST_CASE("PathFollower: with a PathQueue it keeps its way until a new search comes back", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    PathFollower follower({.repathDistance = 0.5F, .repathInterval = 0.0F});
    const Vec2 position{2.5F, 2.5F};
    follower.setTarget({9.5F, 2.5F});
    (void)follower.update(queue, grid, position, 4.0F, kDelta);
    queue.update(grid, nullptr);
    const Vec2 heading = follower.update(queue, grid, position, 4.0F, kDelta);
    REQUIRE(follower.status() == PathStatus::Following);
    const std::vector<Vec2> first(follower.waypoints().begin(), follower.waypoints().end());

    // The target moves: a new search is asked for, and the agent walks the old way meanwhile.
    follower.setTarget({9.5F, 6.5F});
    CHECK(follower.update(queue, grid, position, 4.0F, kDelta) == heading);
    CHECK(follower.searching());
    CHECK(std::vector<Vec2>(follower.waypoints().begin(), follower.waypoints().end()) == first);

    queue.update(grid, nullptr);
    (void)follower.update(queue, grid, position, 4.0F, kDelta);
    CHECK_FALSE(follower.searching());
    CHECK(follower.waypoints().back() == Vec2{9.5F, 6.5F});
    CHECK(follower.searchCount() == 2);
}

TEST_CASE("PathFollower: a result that expired unread is asked for again", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathQueue queue;
    PathFollower follower;
    const Vec2 position{2.5F, 2.5F};
    follower.setTarget({9.5F, 2.5F});
    (void)follower.update(queue, grid, position, 4.0F, kDelta);
    queue.update(grid, nullptr);
    queue.update(grid, nullptr); // the follower missed the window
    (void)follower.update(queue, grid, position, 4.0F, kDelta);
    CHECK(follower.searching());
    CHECK(follower.searchCount() == 2);
    queue.update(grid, nullptr);
    CHECK(follower.update(queue, grid, position, 4.0F, kDelta) != Vec2{0.0F});
    CHECK(follower.status() == PathStatus::Following);
}
