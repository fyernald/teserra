#pragma once

// The files AssetRegistry::loadAsync() reads in the background (#967): a thread of its own reads and prepares
// them one after another, and the main thread takes them back to finish them. Private to the assets module.
//
// Why no JobSystem: its wait() runs any queued job, so the main thread could pick up a long image decode in
// the middle of a frame.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace teserra::assets {

class AssetRegistry::LoadQueue {
public:
    using LoadPtr = std::unique_ptr<BackgroundLoad>;
    /// Reads and prepares a load. Called on the queue's thread, or on the caller's without one.
    using Read = std::function<void(BackgroundLoad&)>;

    /// Without `threaded`, each load is read by the call that takes it.
    LoadQueue(Read read, bool threaded);
    /// Waits for the file being read and drops the rest.
    ~LoadQueue();

    LoadQueue(const LoadQueue&) = delete;
    LoadQueue& operator=(const LoadQueue&) = delete;
    LoadQueue(LoadQueue&&) = delete;
    LoadQueue& operator=(LoadQueue&&) = delete;

    void push(LoadPtr load, AssetPriority priority);

    /// A load that is read, the first read first; null when there is none. With `wait`, null only when no
    /// load is left at all.
    [[nodiscard]] LoadPtr takeRead(bool wait);

    /// The load of `handle`, read: on this thread if it still waited in the queue, or when the thread is done
    /// with it. Null when the queue does not have it.
    [[nodiscard]] LoadPtr take(AssetHandle handle);

    /// Whether it has no load, neither to read nor read.
    [[nodiscard]] bool isIdle();

    /// Forgets the load of `handle`, whose asset is gone.
    void cancel(AssetHandle handle);

private:
    void threadLoop();
    // Whether no load waits or is being read. m_mutex must be held.
    [[nodiscard]] bool nothingToRead() const;
    // The next load to read, by priority; null when none waits. m_mutex must be held.
    [[nodiscard]] LoadPtr nextWaiting();
    // The load of `handle` out of `loads`, or null. m_mutex must be held.
    [[nodiscard]] static LoadPtr extract(std::deque<LoadPtr>& loads, AssetHandle handle);

    Read m_read;
    bool m_threaded;
    // Guards everything below, always taken with std::lock_guard (std::unique_lock for m_signal's waits).
    // Never held while a file is read.
    std::mutex m_mutex;
    std::condition_variable m_signal;             // a load was pushed or read, or the queue ends
    std::array<std::deque<LoadPtr>, 3> m_waiting; // by AssetPriority
    std::deque<LoadPtr> m_finished;               // read, for the main thread
    AssetHandle m_reading{};                      // what the thread reads now, or null
    bool m_dropReading = false;                   // it was cancelled
    bool m_stopping = false;
    std::jthread m_thread; // last, so that it ends before what it uses
};

} // namespace teserra::assets
