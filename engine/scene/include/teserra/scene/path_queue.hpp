#pragma once

// Path searches of many agents on the job system (docs/architecture/ecs.md#path-searches, part of #586):
// agents ask a PathQueue for ways during the frame, and update() runs the searches asked for since the last
// batch on worker threads, each worker with a PathFinder of its own, so a frame never waits on a search.
// A search is ready after the update() that finds its batch done: the one that starts it when there are no
// workers, a later one otherwise.
//
//   PathQueue paths;                                            // one per grid, in a resource
//
//   // In the agents' system: ask, and read what an earlier update() finished.
//   const PathTicket ticket = paths.request(position, target);
//   if (const PathResult way = paths.result(ticket); way.status == PathQueryStatus::Found) {
//       // walk to way.waypoints[0], then [1], ...
//   }
//
//   // Once a frame, after the agents: takes the finished batch and starts the next.
//   paths.update(grid, &ctx.jobs());

#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/path_finder.hpp>

#include <span>
#include <vector>

namespace teserra::scene {

/// A search asked of a PathQueue. A default ticket asks for nothing: its result is Expired.
struct PathTicket {
    /// The slot of the queue that holds the search.
    u32 slot = 0;
    /// Which use of the slot; 0 is never one.
    u32 generation = 0;

    /// Whether the two tickets name the same search.
    friend bool operator==(const PathTicket&, const PathTicket&) = default;
};

/// Where a search of a PathQueue is.
enum class PathQueryStatus : u8 {
    /// Asked for, and not finished by an update() yet.
    Pending,
    /// Finished with a way: PathResult::waypoints holds it.
    Found,
    /// Finished without a way, for the reasons PathFinder::find() gives.
    NotFound,
    /// No such search: the ticket is a default one, or its result was readable until an update() that has
    /// since run.
    Expired,
};

/// What PathQueue::result() gives for a ticket.
struct PathResult {
    /// Whether the search has finished, and how.
    PathQueryStatus status = PathQueryStatus::Expired;
    /// Found: the waypoints PathFinder::find() writes, ending at the target. Valid until the next update().
    std::span<const Vec2> waypoints{};
    /// Found: the cost of the way, as PathFinder::lastCost().
    u32 cost = 0;
    /// Finished: the revision of the grid it searched, as NavGrid::revision() gave it.
    u64 revision = 0;
};

/// How a PathQueue runs its batches.
struct PathQueueConfig {
    /// The most searches one batch runs; the rest wait for the next. A search that waits is not lost, and
    /// searches run in the order they were asked for. 0 is no limit.
    usize maxBatch = 0;
};

/// Path searches of many agents, run in batches on the job system. Asking and reading never block, and never
/// allocate once the queue has held as many searches, and as long ways, as a steady frame asks for: slots,
/// their waypoints and the workers' PathFinders keep their memory. request(), result() and update() are
/// called from one thread at a time (a system's); the searches run on the job system's workers, on a copy of
/// the grid made when their batch starts, so the game may change its grid at any time.
class PathQueue {
public:
    /// An empty queue.
    explicit PathQueue(const PathQueueConfig& config = {});
    /// Waits for a batch under way.
    ~PathQueue();
    PathQueue(const PathQueue&) = delete;
    PathQueue& operator=(const PathQueue&) = delete;
    PathQueue(PathQueue&&) = delete;
    PathQueue& operator=(PathQueue&&) = delete;

    /// Asks for the cheapest way from `from` to `to`, searched as PathFinder::find() does with `options`. The
    /// result is Pending until an update() finishes the search.
    [[nodiscard]] PathTicket request(Vec2 from, Vec2 to, const PathOptions& options = {});
    /// The search of `ticket`: Pending, then Found or NotFound from the update() that finishes it until the
    /// next update(), and Expired after that. Read the result in that window; a search whose result nobody
    /// reads costs its slot only until it expires.
    [[nodiscard]] PathResult result(PathTicket ticket) const noexcept;

    /// Expires the results of the update() before, takes the batch under way if it is done, and starts a
    /// batch of the searches asked for since on a copy of `grid`. With no worker (`jobs` null or without
    /// threads) the batch runs before it returns, so its results are ready at once. While a batch is under
    /// way, nothing expires and no batch starts: searches asked for meanwhile wait for the next one.
    /// `jobs` must outlive the queue or have finished its work.
    void update(const NavGrid& grid, JobSystem* jobs);
    /// Finishes the batch under way and takes its results, which stay until the next update().
    void wait();

    /// Searches asked for and not finished yet, in a batch or waiting for one.
    [[nodiscard]] usize pending() const noexcept;
    /// Whether a batch is running on the workers.
    [[nodiscard]] bool running() const noexcept { return m_running; }
    /// The searches of the newest batch started.
    [[nodiscard]] usize lastBatchSize() const noexcept { return m_batchSize; }
    /// Searches finished since the queue was made.
    [[nodiscard]] u64 finished() const noexcept { return m_finished; }

private:
    enum class SlotState : u8 {
        Free,
        Queued,
        Running,
        Done,
    };

    // A search asked for: its slot holds what was asked, and its result once a batch has finished it.
    struct Slot {
        Vec2 from{0.0F};
        Vec2 to{0.0F};
        PathOptions options{};
        std::vector<Vec2> waypoints;
        u32 cost = 0;
        u64 revision = 0;
        u32 generation = 0;
        SlotState state = SlotState::Free;
        bool found = false;
    };

    // A search of the batch under way. The workers write only these, which nothing else touches while the
    // batch runs, so asking for more searches (which may grow the slots) never races with them.
    struct Search {
        u32 slot = 0;
        Vec2 from{0.0F};
        Vec2 to{0.0F};
        PathOptions options{};
        std::vector<Vec2> waypoints;
        u32 cost = 0;
        bool found = false;
    };

    // Starts a batch of the searches waiting, on `grid`.
    void startBatch(const NavGrid& grid, JobSystem* jobs);
    // Runs the searches of the batch from `first`, every `stride`th, with `finder`.
    void runBatch(usize first, usize stride, PathFinder& finder);
    // Moves the batch's results into their slots, readable until the next update().
    void takeBatch();
    // Frees the slots whose results the update() before made readable.
    void expireDone();

    PathQueueConfig m_config;
    std::vector<Slot> m_slots;
    std::vector<u32> m_free;     // free slots, reused last in first out
    std::vector<u32> m_queued;   // asked for, in order, waiting for a batch
    std::vector<u32> m_done;     // readable until the next update()
    std::vector<Search> m_batch; // the batch under way or last run: its first m_batchSize, which keep memory
    usize m_batchSize = 0;
    std::vector<PathFinder> m_finders;
    NavGrid m_grid{}; // what the batch under way searches: not written while it runs
    WaitGroup m_group;
    JobSystem* m_jobs = nullptr;
    u64 m_finished = 0;
    bool m_running = false;
};

} // namespace teserra::scene
