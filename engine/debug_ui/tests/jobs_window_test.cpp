// The Jobs window (#354): the load computed from snapshots of a JobSystem's counters, restarting after the
// worker count changes, the requested worker count handed out once, and the window draws.

#include <teserra/debug_ui/jobs_window.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

using namespace teserra;
using namespace teserra::debugui;

namespace {

// Keeps every worker busy for about `duration`.
void busy(JobSystem& jobs, std::chrono::milliseconds duration) {
    jobs.parallelFor(0, jobs.workerCount() + 1, 1, [duration](usize, usize) {
        const auto end = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < end) {
        }
    });
}

} // namespace

TEST_CASE("JobsMonitor: the load is busy time over the interval, per worker", "[debug_ui][jobs]") {
    JobSystem jobs({.workerThreads = 2});
    JobsMonitor monitor;
    CHECK_FALSE(monitor.sample(jobs, 0.0)); // first snapshot
    busy(jobs, std::chrono::milliseconds(20));
    CHECK_FALSE(monitor.sample(jobs, 0.1)); // interval not over yet
    CHECK(monitor.load().workers.empty());

    REQUIRE(monitor.sample(jobs, 1.0));
    const JobsLoad& load = monitor.load();
    REQUIRE(load.workers.size() == 2);
    // At most 20 ms of each second; the calling thread may have taken some slices, so no lower bound per
    // worker.
    for (const f32 worker : load.workers) {
        CHECK(worker >= 0.0F);
        CHECK(worker <= 0.05F);
    }
    CHECK(load.jobsPerSecond > 0.0);
    CHECK(load.average <= 0.05F);
}

TEST_CASE("JobsMonitor: a new worker count starts the measurement over", "[debug_ui][jobs]") {
    JobSystem jobs({.workerThreads = 1});
    JobsMonitor monitor;
    static_cast<void>(monitor.sample(jobs, 0.0));
    busy(jobs, std::chrono::milliseconds(5));
    REQUIRE(monitor.sample(jobs, 1.0));
    CHECK(monitor.load().workers.size() == 1);

    jobs.setWorkerCount(3);
    CHECK_FALSE(monitor.sample(jobs, 1.1)); // restarted from here
    CHECK(monitor.load().workers.empty());
    REQUIRE(monitor.sample(jobs, 2.0));
    CHECK(monitor.load().workers.size() == 3);
}

TEST_CASE("JobsWindow: draws, and no worker count is requested without Apply", "[debug_ui][jobs]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    JobSystem jobs({.workerThreads = 2});
    JobsWindow window;
    debugUi->addWindow("Jobs", [&] { window.draw(jobs); });
    for (int frame = 0; frame < 2; ++frame) {
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
    CHECK_FALSE(window.takeRequestedWorkerCount().has_value());
}
