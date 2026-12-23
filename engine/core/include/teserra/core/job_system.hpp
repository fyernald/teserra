#pragma once

// The job system: a fixed pool of worker threads that run small jobs from one queue
// (docs/architecture/threading.md, ADR-0029).
//
//   JobSystem jobs;                                      // hardware threads - 1 workers
//   WaitGroup group;
//   jobs.submit(group, [&state] { state.decode(); });    // any trivially copyable callable up to 48 bytes
//   jobs.wait(group);                                    // the waiting thread runs queued jobs meanwhile
//
//   // Each call gets its own [first, last) slice of at most `grain` items, so it writes only its slice.
//   jobs.parallelFor(0, sprites.size(), 1024, [&](usize first, usize last) { ... });
//
// The queue is guarded by a std::mutex that is always taken with std::lock_guard (or std::unique_lock where a
// std::condition_variable waits on it); idle workers sleep on that condition variable. Jobs are stored in
// place in a ring buffer allocated once, so submitting allocates nothing. When the ring is full, or there are
// no workers, submit() runs the job at once on the calling thread: work is never dropped or reordered against
// wait().
//
// Rules for jobs: they must not throw (an exception leaving a job on a worker ends the program; one leaving a
// job that runs inline reaches the submitting thread, with the job's group finished), must not
// wait for something only the main thread does, and may submit and wait for jobs of their own (nested waits
// help too, so they cannot deadlock on a full pool). Which engine services jobs may call: threading.md.

#include <teserra/core/types.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace teserra {

/// Counts the jobs of a group that have not finished; JobSystem::wait() returns when it reaches zero. A group
/// can be reused once it is done. It must not be destroyed while jobs of it are queued or running (asserted).
class WaitGroup {
public:
    WaitGroup() = default;
    ~WaitGroup();

    WaitGroup(const WaitGroup&) = delete;
    WaitGroup& operator=(const WaitGroup&) = delete;
    WaitGroup(WaitGroup&&) = delete;
    WaitGroup& operator=(WaitGroup&&) = delete;

    /// True when every job submitted to the group has finished.
    [[nodiscard]] bool isDone() const noexcept { return m_pending.load(std::memory_order_acquire) == 0; }
    /// Jobs submitted to the group that have not finished yet.
    [[nodiscard]] u32 pending() const noexcept { return m_pending.load(std::memory_order_acquire); }

private:
    friend class JobSystem;
    std::atomic<u32> m_pending{0};
};

/// The settings of a JobSystem.
struct JobSystemConfig {
    /// Worker threads. std::nullopt: JobSystem::defaultWorkerCount() (hardware threads - 1, leaving one for
    /// the main thread). 0: no threads; every job runs on the thread that submits it, as before the job
    /// system.
    std::optional<u32> workerThreads{};
    /// Jobs the queue holds at once; submit() runs a job inline while the queue is full.
    u32 queueCapacity = 4096;
};

/// What one thread did since the job system started (or since setWorkerCount()). Read for the debug UI.
struct JobThreadStats {
    /// Jobs it ran.
    u64 jobs = 0;
    /// Time it spent running jobs.
    u64 busyNanoseconds = 0;
};

/// Counters of the whole job system since it started (or since setWorkerCount()).
struct JobSystemStats {
    /// Jobs given to submit() or made by parallelFor().
    u64 submitted = 0;
    /// Of those, jobs run at once on the submitting thread: no workers, or a full queue.
    u64 ranInline = 0;
    /// Jobs run by threads waiting in wait() instead of sleeping (the main thread, or a job's nested wait).
    u64 helped = 0;
    /// Busy time of the threads waiting in wait(), spent running queued jobs.
    u64 helpedNanoseconds = 0;
    /// The most jobs that were queued at once.
    u32 queueHighWater = 0;
};

/// A pool of worker threads and the queue that feeds them. Created and destroyed on one thread (the App's
/// main thread); submit(), wait() and parallelFor() may be called from any thread, jobs included.
class JobSystem {
public:
    /// The largest callable submit() takes, in bytes. Capture pointers or references to bigger state.
    static constexpr usize kMaxJobSize = 48;

    /// Starts the workers (none for 0) and allocates the queue.
    explicit JobSystem(const JobSystemConfig& config = {});
    /// Runs every queued job, then stops and joins the workers.
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;
    JobSystem(JobSystem&&) = delete;
    JobSystem& operator=(JobSystem&&) = delete;

    /// Hardware threads - 1 (at least 1, or 0 on a machine that reports a single hardware thread).
    [[nodiscard]] static u32 defaultWorkerCount() noexcept;

    /// The worker threads; 0 when every job runs inline.
    [[nodiscard]] u32 workerCount() const noexcept { return static_cast<u32>(m_workers.size()); }

    /// Stops the workers once the queue is empty and starts `count` new ones, resetting the statistics. Only
    /// on the thread that created the job system, while no job is queued or running (asserted). The debug
    /// UI's Jobs window calls it between frames.
    void setWorkerCount(u32 count);

    /// Queues `job`, a callable with `void()` signature, as part of `group`. It must be trivially copyable
    /// and at most kMaxJobSize bytes, so the queue stores it in place: capture pointers or references. Runs
    /// it at once on this thread if there are no workers or the queue is full.
    template <typename Callable>
    void submit(WaitGroup& group, Callable&& job);

    /// Returns when every job of `group` has finished. Meanwhile the calling thread runs queued jobs (of any
    /// group), so waiting from a job or from the main thread keeps the pool busy instead of blocking it.
    void wait(WaitGroup& group);

    /// Calls `body(first, last)` for consecutive slices of [begin, end) of `grain` items (the last one may be
    /// shorter), on the workers and the calling thread, and returns when all have finished. Slices start at
    /// begin + k * grain, so the k-th call can write the k-th output slot. With no workers the slices run in
    /// order on the calling thread. `grain` must not be 0 (asserted).
    template <typename Body>
    void parallelFor(usize begin, usize end, usize grain, Body&& body);

    /// The number of slices parallelFor(begin, end, grain, ...) makes.
    [[nodiscard]] static usize sliceCount(usize begin, usize end, usize grain) noexcept {
        return end > begin && grain > 0 ? ((end - begin) + grain - 1) / grain : 0;
    }

    /// The counters of the whole system.
    [[nodiscard]] JobSystemStats stats() const;
    /// What worker `index` (< workerCount()) did.
    [[nodiscard]] JobThreadStats workerStats(u32 index) const noexcept;

    /// The index of the worker thread calling this (in the job system it belongs to), or std::nullopt on any
    /// other thread.
    [[nodiscard]] static std::optional<u32> currentWorker() noexcept;

private:
    struct Job {
        void (*invoke)(const void* storage) = nullptr;
        WaitGroup* group = nullptr;
        alignas(std::max_align_t) std::array<std::byte, kMaxJobSize> storage{};
    };

    // Padded to a cache line, so workers counting their jobs don't write to each other's line.
    struct ThreadCounters {
        std::atomic<u64> jobs{0};
        std::atomic<u64> busyNanoseconds{0};
        std::array<std::byte, 64 - (2 * sizeof(std::atomic<u64>))> padding{};
    };

    // How long an idle thread keeps checking for work before it sleeps on the condition variable.
    static constexpr std::chrono::microseconds kSpinTime{50};

    void start(u32 count);
    void stop();
    void workerLoop(u32 index);
    // Queues the job, or returns false if the queue is full or there are no workers.
    bool push(const Job& job);
    // Takes the oldest queued job; m_mutex must be held and the queue not empty.
    Job pop();
    // Returns when `ready()` is true or kSpinTime has passed, yielding meanwhile.
    template <typename Ready>
    void spin(const Ready& ready);
    // Runs `job`, counts it on `counters` and finishes its group.
    void run(const Job& job, ThreadCounters& counters);
    void runInline(const Job& job);
    // Counts a job of `group` as finished and wakes its waiters. The mutex is only taken to order the
    // wake-up.
    void finish(WaitGroup& group) noexcept;
    class FinishGuard;
    static void assertGrain(usize grain);

    std::vector<std::jthread> m_workers;
    std::vector<ThreadCounters> m_workerCounters; // one per worker, made with the workers
    ThreadCounters m_helperCounters;
    std::atomic<u64> m_submitted{0};
    std::atomic<u64> m_ranInline{0};
    std::thread::id m_owner;

    // Guarded by m_mutex, always taken with std::lock_guard (std::unique_lock only for m_signal's waits).
    mutable std::mutex m_mutex;
    std::condition_variable m_signal; // work queued, a group finished, or stopping
    std::vector<Job> m_ring;
    usize m_head = 0;
    usize m_count = 0;
    u32 m_highWater = 0;
    u32 m_sleepers = 0; // threads waiting on m_signal
    // Written under m_mutex; read without it by spinning threads, which then check again under the mutex.
    std::atomic<usize> m_queued{0};
    std::atomic<bool> m_stopping{false};
};

template <typename Callable>
void JobSystem::submit(WaitGroup& group, Callable&& job) {
    using Fn = std::remove_cvref_t<Callable>;
    static_assert(std::is_invocable_r_v<void, const Fn&>, "A job is called as job() and returns nothing");
    static_assert(std::is_trivially_copyable_v<Fn> && std::is_trivially_destructible_v<Fn>,
                  "A job is stored in place: capture pointers or references, not owning objects");
    static_assert(sizeof(Fn) <= kMaxJobSize, "A job is at most JobSystem::kMaxJobSize bytes: capture less");
    static_assert(alignof(Fn) <= alignof(std::max_align_t), "A job's captures must not be over-aligned");

    Job entry;
    entry.invoke = [](const void* storage) { (*std::launder(static_cast<const Fn*>(storage)))(); };
    entry.group = &group;
    ::new (static_cast<void*>(entry.storage.data())) Fn(std::forward<Callable>(job));

    group.m_pending.fetch_add(1, std::memory_order_relaxed);
    m_submitted.fetch_add(1, std::memory_order_relaxed);
    if (!push(entry)) {
        runInline(entry);
    }
}

template <typename Body>
void JobSystem::parallelFor(usize begin, usize end, usize grain, Body&& body) {
    using Fn = std::remove_reference_t<Body>;
    static_assert(std::is_invocable_v<Fn&, usize, usize>, "parallelFor calls body(first, last)");
    assertGrain(grain);
    const usize slices = sliceCount(begin, end, grain);
    if (slices == 0) {
        return;
    }
    if (m_workers.empty() || slices == 1) {
        for (usize first = begin; first < end; first += grain) {
            body(first, first + grain < end ? first + grain : end);
        }
        return;
    }
    // Every slice but the first is a job; the calling thread runs the first, then helps with the rest.
    WaitGroup group;
    Fn* const target = &body;
    for (usize slice = 1; slice < slices; ++slice) {
        const usize first = begin + (slice * grain);
        const usize last = first + grain < end ? first + grain : end;
        submit(group, [target, first, last] { (*target)(first, last); });
    }
    body(begin, begin + grain);
    wait(group);
}

} // namespace teserra
