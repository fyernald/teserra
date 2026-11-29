#include <teserra/core/job_system.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>

#include <algorithm>
#include <chrono>
#include <format>

namespace teserra {

namespace {

// The job system and worker index of the calling thread; null on threads that are not workers.
thread_local const JobSystem* currentSystem = nullptr;
thread_local u32 currentWorkerIndex = 0;

u64 nowNanoseconds() noexcept {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
}

} // namespace

WaitGroup::~WaitGroup() {
    TESERRA_ASSERT(isDone(), "A WaitGroup was destroyed with {} jobs not finished; wait() for it first",
                   pending());
}

JobSystem::JobSystem(const JobSystemConfig& config)
    : m_owner(std::this_thread::get_id()) {
    TESERRA_ASSERT(config.queueCapacity > 0, "JobSystemConfig::queueCapacity must not be 0");
    m_ring.resize(std::max<u32>(config.queueCapacity, 1));
    start(config.workerThreads.value_or(defaultWorkerCount()));
}

JobSystem::~JobSystem() {
    stop();
}

u32 JobSystem::defaultWorkerCount() noexcept {
    const u32 hardware = std::thread::hardware_concurrency();
    return hardware > 1 ? hardware - 1 : 0;
}

void JobSystem::setWorkerCount(u32 count) {
    TESERRA_ASSERT(std::this_thread::get_id() == m_owner,
                   "JobSystem::setWorkerCount() only on the thread that created the job system");
    TESERRA_ASSERT(!currentWorker().has_value(), "JobSystem::setWorkerCount() must not be called from a job");
    stop();
    m_submitted.store(0, std::memory_order_relaxed);
    m_ranInline.store(0, std::memory_order_relaxed);
    m_helperCounters.jobs.store(0, std::memory_order_relaxed);
    m_helperCounters.busyNanoseconds.store(0, std::memory_order_relaxed);
    {
        const std::lock_guard lock(m_mutex);
        m_highWater = 0;
    }
    start(count);
}

void JobSystem::start(u32 count) {
    {
        const std::lock_guard lock(m_mutex);
        m_stopping.store(false);
    }
    m_workerCounters = std::vector<ThreadCounters>(count);
    m_workers.reserve(count);
    for (u32 index = 0; index < count; ++index) {
        m_workers.emplace_back([this, index] { workerLoop(index); });
    }
}

void JobSystem::stop() {
    {
        // Set under the mutex, so a thread that checked it there and is about to sleep cannot miss the
        // wake-up.
        const std::lock_guard lock(m_mutex);
        m_stopping.store(true);
    }
    m_signal.notify_all();
    m_workers.clear(); // joins; the workers leave once the queue is empty
    // Without workers nothing could still be queued: push() refuses jobs then.
    TESERRA_ASSERT(m_count == 0, "The job system stopped with {} jobs queued", m_count);
}

void JobSystem::workerLoop(u32 index) {
    TESERRA_PROFILE_THREAD_NAME("Teserra worker");
#if TESERRA_WITH_PROFILER
    Profiler::instance().setThreadName(std::format("Worker {}", index)); // its lane in the Profiler window
#endif
    currentSystem = this;
    currentWorkerIndex = index;
    ThreadCounters& counters = m_workerCounters[index];
    while (true) {
        spin([this] { return m_queued.load(std::memory_order_relaxed) > 0 || m_stopping.load(); });
        Job job;
        {
            std::unique_lock lock(m_mutex);
            ++m_sleepers;
            m_signal.wait(lock, [this] { return m_count > 0 || m_stopping.load(); });
            --m_sleepers;
            if (m_count == 0) {
                break; // stopping, and the queue is drained
            }
            job = pop();
        }
        run(job, counters);
    }
    currentSystem = nullptr;
}

bool JobSystem::push(const Job& job) {
    bool wake = false;
    {
        const std::lock_guard lock(m_mutex);
        if (m_workers.empty() || m_stopping.load() || m_count == m_ring.size()) {
            return false;
        }
        m_ring[(m_head + m_count) % m_ring.size()] = job;
        ++m_count;
        m_queued.store(m_count, std::memory_order_relaxed);
        m_highWater = std::max(m_highWater, static_cast<u32>(m_count));
        wake = m_sleepers > 0;
    }
    // A spinning worker finds the job by itself; only a sleeping one needs the (costly) notification.
    if (wake) {
        m_signal.notify_one();
    }
    return true;
}

JobSystem::Job JobSystem::pop() {
    const Job job = m_ring[m_head];
    m_head = (m_head + 1) % m_ring.size();
    --m_count;
    m_queued.store(m_count, std::memory_order_relaxed);
    return job;
}

void JobSystem::wait(WaitGroup& group) {
    while (!group.isDone()) {
        spin([&] { return group.isDone() || m_queued.load(std::memory_order_relaxed) > 0; });
        Job job;
        {
            std::unique_lock lock(m_mutex);
            ++m_sleepers;
            m_signal.wait(lock, [&] { return group.isDone() || m_count > 0; });
            --m_sleepers;
            if (group.isDone()) {
                return;
            }
            job = pop();
        }
        // A worker waiting inside a job counts what it helps with as its own work.
        run(job, currentSystem == this ? m_workerCounters[currentWorkerIndex] : m_helperCounters);
    }
}

template <typename Ready>
void JobSystem::spin(const Ready& ready) {
    // Waking a thread that sleeps on the condition variable takes tens of microseconds on Windows, as long as
    // a whole slice of a typical parallelFor; checking for a while first keeps workers that have just
    // finished a job ready for the next one, e.g. the next phase's parallelFor in the same frame. Bounded, so
    // idle workers between frames sleep.
    const auto deadline = std::chrono::steady_clock::now() + kSpinTime;
    for (u32 round = 1; !ready(); ++round) {
        if (round % 16 == 0 && std::chrono::steady_clock::now() >= deadline) {
            return;
        }
        std::this_thread::yield();
    }
}

// Finishes a job's group when the job returns, and also when it throws: an inline job's exception then
// reaches the submitting thread (a test's assert handler) with the group consistent, instead of a group that
// never finishes.
class JobSystem::FinishGuard {
public:
    FinishGuard(JobSystem& system, WaitGroup& group) noexcept
        : m_system(system), m_group(group) {}
    FinishGuard(const FinishGuard&) = delete;
    FinishGuard& operator=(const FinishGuard&) = delete;
    FinishGuard(FinishGuard&&) = delete;
    FinishGuard& operator=(FinishGuard&&) = delete;
    ~FinishGuard() { m_system.finish(m_group); }

private:
    JobSystem& m_system;
    WaitGroup& m_group;
};

void JobSystem::run(const Job& job, ThreadCounters& counters) {
    const FinishGuard finishing(*this, *job.group);
    const u64 start = nowNanoseconds();
    {
        TESERRA_PROFILE_SCOPE("Job");
        job.invoke(job.storage.data());
    }
    counters.busyNanoseconds.fetch_add(nowNanoseconds() - start, std::memory_order_relaxed);
    counters.jobs.fetch_add(1, std::memory_order_relaxed);
}

void JobSystem::runInline(const Job& job) {
    m_ranInline.fetch_add(1, std::memory_order_relaxed);
    const FinishGuard finishing(*this, *job.group);
    job.invoke(job.storage.data());
}

void JobSystem::finish(WaitGroup& group) noexcept { // NOLINT(bugprone-exception-escape)
    if (group.m_pending.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // Taking the mutex orders this against a waiter that checked isDone() under it and is about to sleep,
        // so the notification cannot be lost. The group may be destroyed as soon as the count is zero: only
        // the job system is touched from here on.
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            wake = m_sleepers > 0;
        }
        if (wake) {
            m_signal.notify_all();
        }
    }
}

void JobSystem::assertGrain([[maybe_unused]] usize grain) {
    TESERRA_ASSERT(grain > 0, "JobSystem::parallelFor() needs a grain of at least 1");
}

JobSystemStats JobSystem::stats() const {
    JobSystemStats result{
        .submitted = m_submitted.load(std::memory_order_relaxed),
        .ranInline = m_ranInline.load(std::memory_order_relaxed),
        .helped = m_helperCounters.jobs.load(std::memory_order_relaxed),
        .helpedNanoseconds = m_helperCounters.busyNanoseconds.load(std::memory_order_relaxed),
    };
    const std::lock_guard lock(m_mutex);
    result.queueHighWater = m_highWater;
    return result;
}

JobThreadStats JobSystem::workerStats(u32 index) const noexcept {
    if (index >= workerCount()) {
        return {};
    }
    const ThreadCounters& counters = m_workerCounters[index];
    return {.jobs = counters.jobs.load(std::memory_order_relaxed),
            .busyNanoseconds = counters.busyNanoseconds.load(std::memory_order_relaxed)};
}

std::optional<u32> JobSystem::currentWorker() noexcept {
    return currentSystem != nullptr ? std::optional<u32>{currentWorkerIndex} : std::nullopt;
}

} // namespace teserra
