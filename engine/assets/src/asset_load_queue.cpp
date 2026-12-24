#include "asset_load_queue.hpp"

#include <algorithm>
#include <ranges>
#include <utility>

namespace teserra::assets {

AssetRegistry::LoadQueue::LoadQueue(Read read, bool threaded)
    : m_read(std::move(read)), m_threaded(threaded) {
    if (threaded) {
        m_thread = std::jthread([this] { threadLoop(); });
    }
}

AssetRegistry::LoadQueue::~LoadQueue() {
    {
        const std::lock_guard lock(m_mutex);
        m_stopping = true;
    }
    m_signal.notify_all();
}

void AssetRegistry::LoadQueue::push(LoadPtr load, AssetPriority priority) {
    {
        const std::lock_guard lock(m_mutex);
        m_waiting[static_cast<usize>(priority)].push_back(std::move(load));
    }
    m_signal.notify_all();
}

AssetRegistry::LoadQueue::LoadPtr AssetRegistry::LoadQueue::takeRead(bool wait) {
    LoadPtr load;
    {
        std::unique_lock lock(m_mutex);
        if (m_threaded && wait) {
            m_signal.wait(lock, [this] { return !m_finished.empty() || nothingToRead(); });
        }
        if (!m_finished.empty()) {
            load = std::move(m_finished.front());
            m_finished.pop_front();
            return load;
        }
        if (m_threaded) {
            return nullptr;
        }
        load = nextWaiting();
    }
    if (load != nullptr) {
        m_read(*load);
    }
    return load;
}

AssetRegistry::LoadQueue::LoadPtr AssetRegistry::LoadQueue::take(AssetHandle handle) {
    LoadPtr load;
    {
        std::unique_lock lock(m_mutex);
        m_signal.wait(lock, [&] { return m_reading != handle; });
        load = extract(m_finished, handle);
        if (load != nullptr) {
            return load;
        }
        for (std::deque<LoadPtr>& waiting : m_waiting) {
            if (load == nullptr) {
                load = extract(waiting, handle);
            }
        }
    }
    if (load != nullptr) {
        m_read(*load);
    }
    return load;
}

bool AssetRegistry::LoadQueue::isIdle() {
    const std::lock_guard lock(m_mutex);
    return m_finished.empty() && nothingToRead();
}

bool AssetRegistry::LoadQueue::nothingToRead() const {
    return m_reading.isNull() &&
           std::ranges::all_of(m_waiting, [](const auto& waiting) { return waiting.empty(); });
}

void AssetRegistry::LoadQueue::cancel(AssetHandle handle) {
    LoadPtr dropped; // destroyed after the lock is released
    const std::lock_guard lock(m_mutex);
    if (m_reading == handle) {
        m_dropReading = true;
        return;
    }
    dropped = extract(m_finished, handle);
    for (std::deque<LoadPtr>& waiting : m_waiting) {
        if (dropped == nullptr) {
            dropped = extract(waiting, handle);
        }
    }
}

void AssetRegistry::LoadQueue::threadLoop() {
    while (true) {
        LoadPtr load;
        {
            std::unique_lock lock(m_mutex);
            m_signal.wait(lock, [&] {
                load = m_stopping ? nullptr : nextWaiting();
                return m_stopping || load != nullptr;
            });
            if (load == nullptr) {
                return; // stopping
            }
            m_reading = load->handle;
        }
        m_read(*load);
        {
            const std::lock_guard lock(m_mutex);
            m_reading = {};
            if (!std::exchange(m_dropReading, false)) {
                m_finished.push_back(std::move(load));
            }
        }
        m_signal.notify_all();
    }
}

AssetRegistry::LoadQueue::LoadPtr AssetRegistry::LoadQueue::nextWaiting() {
    for (std::deque<LoadPtr>& waiting : std::views::reverse(m_waiting)) {
        if (!waiting.empty()) {
            LoadPtr load = std::move(waiting.front());
            waiting.pop_front();
            return load;
        }
    }
    return nullptr;
}

AssetRegistry::LoadQueue::LoadPtr AssetRegistry::LoadQueue::extract(std::deque<LoadPtr>& loads,
                                                                    AssetHandle handle) {
    const auto found =
        std::ranges::find_if(loads, [&](const LoadPtr& load) { return load->handle == handle; });
    if (found == loads.end()) {
        return nullptr;
    }
    LoadPtr load = std::move(*found);
    loads.erase(found);
    return load;
}

} // namespace teserra::assets
