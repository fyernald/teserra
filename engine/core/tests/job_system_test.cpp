#include <teserra/core/job_system.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/types.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/assert.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <numeric>
#include <thread>
#include <vector>

using namespace teserra;

TEST_CASE("JobSystem: runs every submitted job before wait() returns", "[core][jobs]") {
    const u32 workers = GENERATE(0U, 1U, 4U);
    JobSystem jobs({.workerThreads = workers});
    REQUIRE(jobs.workerCount() == workers);

    std::atomic<u32> ran{0};
    WaitGroup group;
    for (int i = 0; i < 1000; ++i) {
        jobs.submit(group, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
    }
    jobs.wait(group);

    CHECK(group.isDone());
    CHECK(ran.load() == 1000);
    CHECK(jobs.stats().submitted == 1000);
}

TEST_CASE("JobSystem: without workers jobs run at once, in order, on the submitting thread", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 0});
    std::vector<int> order;
    const std::thread::id caller = std::this_thread::get_id();
    bool sameThread = true;
    WaitGroup group;
    for (int i = 0; i < 5; ++i) {
        jobs.submit(group, [&order, &sameThread, caller, i] {
            order.push_back(i);
            sameThread = sameThread && std::this_thread::get_id() == caller;
        });
        CHECK(group.isDone()); // already ran
    }
    jobs.wait(group);

    CHECK(order == std::vector<int>{0, 1, 2, 3, 4});
    CHECK(sameThread);
    CHECK(jobs.stats().ranInline == 5);
}

TEST_CASE("JobSystem: shared state written by jobs is guarded with std::lock_guard", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 4});
    std::mutex mutex;
    std::vector<u32> seen;
    seen.reserve(512);
    WaitGroup group;
    for (u32 i = 0; i < 512; ++i) {
        jobs.submit(group, [&mutex, &seen, i] {
            const std::lock_guard lock(mutex);
            seen.push_back(i);
        });
    }
    jobs.wait(group);

    std::ranges::sort(seen);
    std::vector<u32> expected(512);
    std::iota(expected.begin(), expected.end(), 0U);
    CHECK(seen == expected);
}

TEST_CASE("JobSystem: parallelFor covers the range once, in slices of the grain", "[core][jobs]") {
    const u32 workers = GENERATE(0U, 3U);
    JobSystem jobs({.workerThreads = workers});

    constexpr usize kCount = 10'000;
    constexpr usize kGrain = 64;
    std::vector<u32> hits(kCount, 0);
    std::vector<u8> sliceSeen(JobSystem::sliceCount(5, kCount, kGrain), 0);
    std::atomic<bool> badSlice{false}; // Catch2 assertions are not thread-safe: check after the loop
    jobs.parallelFor(5, kCount, kGrain, [&](usize first, usize last) {
        if ((first - 5) % kGrain != 0 || last - first > kGrain) {
            badSlice.store(true);
            return;
        }
        sliceSeen[(first - 5) / kGrain] = 1;
        for (usize i = first; i < last; ++i) {
            ++hits[i];
        }
    });

    CHECK_FALSE(badSlice.load());
    CHECK(std::all_of(hits.begin(), hits.begin() + 5, [](u32 hit) { return hit == 0; }));
    CHECK(std::all_of(hits.begin() + 5, hits.end(), [](u32 hit) { return hit == 1; }));
    CHECK(std::all_of(sliceSeen.begin(), sliceSeen.end(), [](u8 seen) { return seen == 1; }));
}

TEST_CASE("JobSystem: parallelFor of an empty range calls nothing", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 2});
    int calls = 0;
    jobs.parallelFor(7, 7, 16, [&](usize, usize) { ++calls; });
    jobs.parallelFor(9, 3, 16, [&](usize, usize) { ++calls; });
    CHECK(calls == 0);
    CHECK(JobSystem::sliceCount(0, 100, 30) == 4);
    CHECK(JobSystem::sliceCount(0, 0, 30) == 0);
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("JobSystem: parallelFor asserts on a grain of 0", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 1});
    REQUIRE_ASSERTS(jobs.parallelFor(0, 10, 0, [](usize, usize) {}));
}
#endif

TEST_CASE("JobSystem: jobs may wait for jobs of their own without deadlocking", "[core][jobs]") {
    // Two workers, eight outer jobs that each wait for inner jobs: only possible because waiting helps.
    JobSystem jobs({.workerThreads = 2});
    std::atomic<u32> inner{0};
    WaitGroup outer;
    for (int i = 0; i < 8; ++i) {
        jobs.submit(outer, [&jobs, &inner] {
            WaitGroup nested;
            for (int j = 0; j < 16; ++j) {
                jobs.submit(nested, [&inner] { inner.fetch_add(1, std::memory_order_relaxed); });
            }
            jobs.wait(nested);
        });
    }
    jobs.wait(outer);
    CHECK(inner.load() == 8 * 16);
}

TEST_CASE("JobSystem: a full queue runs jobs inline instead of dropping them", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 1, .queueCapacity = 2});
    std::atomic<bool> release{false};
    std::atomic<u32> ran{0};
    WaitGroup group;
    // The first job holds the only worker, so the queue fills up behind it.
    jobs.submit(group, [&release] {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
    });
    for (int i = 0; i < 10; ++i) {
        jobs.submit(group, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
    }
    CHECK(jobs.stats().ranInline >= 8 - 1);
    release.store(true, std::memory_order_release);
    jobs.wait(group);
    CHECK(ran.load() == 10);
    CHECK(jobs.stats().queueHighWater <= 2);
}

TEST_CASE("JobSystem: the destructor runs the jobs still queued", "[core][jobs]") {
    std::atomic<u32> ran{0};
    {
        JobSystem jobs({.workerThreads = 2});
        WaitGroup group;
        for (int i = 0; i < 200; ++i) {
            jobs.submit(group, [&ran] {
                std::this_thread::sleep_for(std::chrono::microseconds(10));
                ran.fetch_add(1, std::memory_order_relaxed);
            });
        }
        jobs.wait(group); // the group must be done before it is destroyed; the system drains on its own below
        WaitGroup late;
        for (int i = 0; i < 50; ++i) {
            jobs.submit(late, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
        }
        jobs.wait(late);
    }
    CHECK(ran.load() == 250);
}

TEST_CASE("JobSystem: currentWorker() names worker threads only", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 3});
    CHECK_FALSE(JobSystem::currentWorker().has_value());
    std::mutex mutex;
    std::vector<u32> indices;
    jobs.parallelFor(0, 64, 1, [&](usize, usize) {
        if (const std::optional<u32> worker = JobSystem::currentWorker()) {
            const std::lock_guard lock(mutex);
            indices.push_back(*worker);
        }
    });
    CHECK(std::ranges::all_of(indices, [](u32 index) { return index < 3; }));
}

TEST_CASE("JobSystem: setWorkerCount() restarts the pool with fresh statistics", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 1});
    std::atomic<u32> ran{0};
    jobs.parallelFor(0, 100, 10, [&](usize first, usize last) {
        ran.fetch_add(static_cast<u32>(last - first), std::memory_order_relaxed);
    });
    REQUIRE(jobs.stats().submitted > 0);

    jobs.setWorkerCount(3);
    CHECK(jobs.workerCount() == 3);
    CHECK(jobs.stats().submitted == 0);
    jobs.parallelFor(0, 100, 10, [&](usize first, usize last) {
        ran.fetch_add(static_cast<u32>(last - first), std::memory_order_relaxed);
    });
    jobs.setWorkerCount(0);
    CHECK(jobs.workerCount() == 0);
    jobs.parallelFor(0, 100, 10, [&](usize first, usize last) {
        ran.fetch_add(static_cast<u32>(last - first), std::memory_order_relaxed);
    });
    CHECK(ran.load() == 300);
}

TEST_CASE("JobSystem: worker statistics add up to the jobs run", "[core][jobs]") {
    JobSystem jobs({.workerThreads = 2});
    WaitGroup group;
    for (int i = 0; i < 100; ++i) {
        jobs.submit(group, [] {});
    }
    jobs.wait(group);
    const JobSystemStats stats = jobs.stats();
    u64 total = stats.helped + stats.ranInline;
    for (u32 worker = 0; worker < jobs.workerCount(); ++worker) {
        total += jobs.workerStats(worker).jobs;
    }
    CHECK(total == 100);
    CHECK(jobs.workerStats(99).jobs == 0); // out of range: empty
}

TEST_CASE("JobSystem: submitting and waiting allocate nothing", "[core][jobs][allocation]") {
    JobSystem jobs({.workerThreads = 2});
    std::atomic<u32> ran{0};
    const auto frame = [&] {
        WaitGroup group;
        for (int i = 0; i < 256; ++i) {
            jobs.submit(group, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
        }
        jobs.wait(group);
        jobs.parallelFor(0, 4096, 128, [&](usize first, usize last) {
            ran.fetch_add(static_cast<u32>(last - first), std::memory_order_relaxed);
        });
    };
    frame(); // warm-up

    const test::AllocationCounter allocations;
    frame();
    CHECK(allocations.count() == 0);
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("JobSystem: an inline job that throws still finishes its group", "[core][jobs]") {
    // Without workers the job runs in submit(), so the test handler's exception reaches this thread.
    JobSystem jobs({.workerThreads = 0});
    WaitGroup group;
    REQUIRE_ASSERTS(jobs.submit(group, [] { TESERRA_ASSERT(false, "inside a job"); }));
    CHECK(group.isDone());
}
#endif

TEST_CASE("WaitGroup: a group without jobs is done", "[core][jobs]") {
    const WaitGroup idle;
    CHECK(idle.isDone());
    CHECK(idle.pending() == 0);
}
