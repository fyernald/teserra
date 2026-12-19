#pragma once

// Path searches of many agents on a navigation mesh, on the job system
// (docs/architecture/ecs.md#path-searches, part of #586): the same as a PathQueue, which searches a grid,
// with a NavMeshPathFinder for each job.
//
//   NavMeshPathQueue paths;                                     // one per mesh, in a resource
//   const PathTicket ticket = paths.request(position, target);  // in the agents' system
//   if (const PathResult way = paths.result(ticket); way.status == PathQueryStatus::Found) { ... }
//   paths.update(mesh, &ctx.jobs());                            // once a frame, after the agents
//
// A mesh never changes, so a batch holds the one it started on (a shared pointer) while the game may pass
// another mesh at any time.

#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/nav_mesh.hpp>
#include <teserra/scene/path_queue.hpp>

#include <memory>
#include <span>
#include <vector>

namespace teserra::scene {

/// How a NavMeshPathQueue runs its batches.
struct NavMeshPathQueueConfig {
    /// The most searches one batch runs; the rest wait for the next. 0 is no limit.
    usize maxBatch = 0;
};

/// Path searches of many agents on a NavMesh, run in batches on the job system, with the tickets and results
/// of PathQueue (a result's `cost` and `revision` are 0: a mesh has neither). Asking and reading never block
/// and never allocate once the queue has held as many searches, and as long ways, as a steady frame asks
/// for. request(), result() and update() are called from one thread at a time (a system's).
class NavMeshPathQueue {
public:
    /// An empty queue.
    explicit NavMeshPathQueue(const NavMeshPathQueueConfig& config = {});
    /// Waits for a batch under way.
    ~NavMeshPathQueue();
    NavMeshPathQueue(const NavMeshPathQueue&) = delete;
    NavMeshPathQueue& operator=(const NavMeshPathQueue&) = delete;
    NavMeshPathQueue(NavMeshPathQueue&&) = delete;
    NavMeshPathQueue& operator=(NavMeshPathQueue&&) = delete;

    /// Asks for the way from `from` to `to`, searched as NavMeshPathFinder::find() does with `options`. The
    /// result is Pending until an update() finishes the search.
    [[nodiscard]] PathTicket request(Vec2 from, Vec2 to, const NavMeshPathOptions& options = {});
    /// The search of `ticket`: Pending, then Found or NotFound from the update() that finishes it until the
    /// next update(), and Expired after that.
    [[nodiscard]] PathResult result(PathTicket ticket) const noexcept;

    /// Expires the results of the update() before, takes the batch under way if it is done, and starts a
    /// batch of the searches asked for since on `mesh`, which the batch keeps until it is done. With no
    /// worker (`jobs` null or without threads) the batch runs before it returns. While a batch is under way
    /// nothing expires and no batch starts. `jobs` must outlive the queue or have finished its work.
    void update(std::shared_ptr<const NavMesh> mesh, JobSystem* jobs);
    /// Finishes the batch under way and takes its results, which stay until the next update().
    void wait();

    /// Searches asked for and not finished yet, in a batch or waiting for one.
    [[nodiscard]] usize pending() const noexcept;
    /// Whether a batch is running on the workers.
    [[nodiscard]] bool running() const noexcept { return m_running; }
    /// Searches finished since the queue was made.
    [[nodiscard]] u64 finished() const noexcept { return m_finished; }

private:
    enum class SlotState : u8 {
        Free,
        Queued,
        Running,
        Done,
    };

    // A search asked for: what was asked, and its result once a batch has finished it.
    struct Slot {
        Vec2 from{0.0F};
        Vec2 to{0.0F};
        NavMeshPathOptions options{};
        std::vector<Vec2> waypoints;
        u32 generation = 0;
        SlotState state = SlotState::Free;
        bool found = false;
    };

    // A search of the batch under way: the workers write only these.
    struct Search {
        u32 slot = 0;
        Vec2 from{0.0F};
        Vec2 to{0.0F};
        NavMeshPathOptions options{};
        std::vector<Vec2> waypoints;
        bool found = false;
    };

    void startBatch(JobSystem* jobs);
    void runBatch(usize first, usize stride, NavMeshPathFinder& finder);
    void takeBatch();
    void expireDone();

    NavMeshPathQueueConfig m_config;
    std::vector<Slot> m_slots;
    std::vector<u32> m_free;
    std::vector<u32> m_queued;
    std::vector<u32> m_done;
    std::vector<Search> m_batch;
    usize m_batchSize = 0;
    std::vector<NavMeshPathFinder> m_finders;
    std::shared_ptr<const NavMesh> m_mesh; // what the batch under way searches
    WaitGroup m_group;
    JobSystem* m_jobs = nullptr;
    u64 m_finished = 0;
    bool m_running = false;
};

} // namespace teserra::scene
