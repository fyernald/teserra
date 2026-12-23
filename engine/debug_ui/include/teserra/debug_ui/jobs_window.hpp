#pragma once

// The debug UI's Jobs window (#354, docs/architecture/threading.md): how busy each worker of a JobSystem is,
// how many jobs run, and a control that changes the worker count while the game runs.
//
//   JobsWindow jobsWindow;
//   debugUi.addWindow("Jobs", [&] { jobsWindow.draw(app.jobs()); });
//   ...
//   if (const std::optional<u32> count = jobsWindow.takeRequestedWorkerCount()) {   // between frames
//       app.jobs().setWorkerCount(*count);
//   }

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <optional>
#include <vector>

namespace teserra::debugui {

/// The load of a job system over the last sampling interval, from the difference of two snapshots of its
/// statistics.
struct JobsLoad {
    /// Per worker: the share of the interval it spent running jobs, 0 to 1.
    std::vector<f32> workers;
    /// The share of the interval threads waiting in wait() (mostly the main thread) spent running jobs.
    f32 helpers = 0.0F;
    /// The workers' mean load.
    f32 average = 0.0F;
    /// Jobs submitted per second.
    f64 jobsPerSecond = 0.0;
    /// Jobs per second that ran inline: no workers, or a full queue.
    f64 inlinePerSecond = 0.0;
};

/// The counters of a JobSystem at one moment, for JobsMonitor. (At namespace scope: Clang 18 cannot emplace
/// an std::optional of a nested struct with member initializers inside its enclosing class.)
struct JobsSnapshot {
    /// When the snapshot was taken, in seconds.
    f64 seconds = 0.0;
    /// The job system's counters.
    JobSystemStats stats{};
    /// The counters of each worker thread.
    std::vector<JobThreadStats> workers;
};

/// Turns snapshots of a JobSystem's counters into its load. Separate from drawing, so it can be tested.
class JobsMonitor {
public:
    /// The length of the interval the load is averaged over.
    static constexpr f64 kIntervalSeconds = 0.5;

    /// Takes a snapshot of `jobs` at `nowSeconds` (any steady clock). Once kIntervalSeconds have passed since
    /// the previous snapshot, updates load() and returns true. A changed worker count (or counters that went
    /// back, after JobSystem::setWorkerCount()) starts over from this snapshot.
    bool sample(const JobSystem& jobs, f64 nowSeconds);

    /// The load over the last full interval; empty before the first one.
    [[nodiscard]] const JobsLoad& load() const noexcept { return m_load; }

private:
    void take(const JobSystem& jobs, f64 nowSeconds, JobsSnapshot& into) const;

    std::optional<JobsSnapshot> m_previous;
    JobsSnapshot m_current;
    JobsLoad m_load;
};

/// The Jobs window's state: the monitor, a short history of the mean load, and the worker count being edited.
class JobsWindow {
public:
    /// Draws into the current ImGui window: the worker count with a slider and an Apply button, a bar per
    /// worker (and one for the waiting threads) with its load, a graph of the mean load, and the job rates.
    /// With `parallelSystems`, also a checkbox for it: whether waves of parallel ECS systems run in parallel.
    void draw(const JobSystem& jobs, bool* parallelSystems = nullptr);

    /// The worker count Apply asked for since the last call, once. The owner applies it between frames with
    /// JobSystem::setWorkerCount(), never while jobs run.
    [[nodiscard]] std::optional<u32> takeRequestedWorkerCount() noexcept;

private:
    static constexpr usize kHistory = 120;

    JobsMonitor m_monitor;
    std::array<f32, kHistory> m_history{};
    usize m_historyNext = 0;
    usize m_historyCount = 0;
    int m_editedWorkers = -1; // -1: follow the job system's count
    std::optional<u32> m_requested;
};

} // namespace teserra::debugui
