// JobSystem micro-benchmarks (#352, #353, ADR-0029): what a job costs and how parallelFor scales with the
// worker count. Run the Release build: `teserra_core_bench "[jobs]"`.
//
// - empty jobs: 1 000 jobs that do nothing, submitted and waited for; the per-job overhead of the shared
//   std::mutex queue (divide the mean by 1 000).
// - parallelFor: a per-item computation of about 50 ns (a few dozen floating-point operations, roughly what
//   transforming and culling one sprite costs) over 10 000, 100 000 and 1 000 000 items, grain 1 024, with
//   0 (serial), 1, 2, 4, 8 and all workers.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <thread>
#include <vector>

using namespace teserra;

namespace {

// About 50 ns of arithmetic per item, written into the item's own slot.
void work(std::vector<f32>& out, usize first, usize last) {
    for (usize i = first; i < last; ++i) {
        f32 value = static_cast<f32>(i);
        for (int step = 0; step < 8; ++step) {
            value = std::sqrt((value * 1.0001F) + 3.0F) + std::sin(value);
        }
        out[i] = value;
    }
}

std::vector<u32> workerCounts() {
    std::vector<u32> counts{0, 1, 2, 4, 8};
    const u32 all = JobSystem::defaultWorkerCount();
    std::erase_if(counts, [all](u32 count) { return count > all; });
    if (std::ranges::find(counts, all) == counts.end()) {
        counts.push_back(all);
    }
    return counts;
}

} // namespace

TEST_CASE("JobSystem: empty job overhead", "[!benchmark][core][jobs]") {
    for (const u32 workers : workerCounts()) {
        JobSystem jobs({.workerThreads = workers});
        BENCHMARK(std::format("1000 empty jobs, {} workers", workers)) {
            WaitGroup group;
            for (int i = 0; i < 1000; ++i) {
                jobs.submit(group, [] {});
            }
            jobs.wait(group);
            return group.isDone();
        };
    }
}

TEST_CASE("JobSystem: parallelFor scaling", "[!benchmark][core][jobs]") {
    for (const usize items : {usize{10'000}, usize{100'000}, usize{1'000'000}}) {
        std::vector<f32> out(items);
        for (const u32 workers : workerCounts()) {
            JobSystem jobs({.workerThreads = workers});
            BENCHMARK(std::format("{} items, {} workers", items, workers)) {
                jobs.parallelFor(0, items, 1024, [&out](usize first, usize last) { work(out, first, last); });
                return out[items / 2];
            };
        }
    }
}
