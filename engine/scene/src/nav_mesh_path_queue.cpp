#include <teserra/scene/nav_mesh_path_queue.hpp>

#include <algorithm>
#include <utility>

namespace teserra::scene {

NavMeshPathQueue::NavMeshPathQueue(const NavMeshPathQueueConfig& config)
    : m_config(config) {
}

NavMeshPathQueue::~NavMeshPathQueue() {
    // A job system that is gone has run every job it had, so the group is done and it is not touched.
    if (!m_group.isDone()) {
        m_jobs->wait(m_group);
    }
}

PathTicket NavMeshPathQueue::request(Vec2 from, Vec2 to, const NavMeshPathOptions& options) {
    u32 index = 0;
    if (m_free.empty()) {
        index = static_cast<u32>(m_slots.size());
        m_slots.emplace_back();
    } else {
        index = m_free.back();
        m_free.pop_back();
    }
    Slot& slot = m_slots[index];
    ++slot.generation; // a slot's first use is generation 1, so a default ticket names no search
    slot.from = from;
    slot.to = to;
    slot.options = options;
    slot.state = SlotState::Queued;
    m_queued.push_back(index);
    return {.slot = index, .generation = slot.generation};
}

PathResult NavMeshPathQueue::result(PathTicket ticket) const noexcept {
    if (ticket.slot >= m_slots.size() || m_slots[ticket.slot].generation != ticket.generation) {
        return {};
    }
    const Slot& slot = m_slots[ticket.slot];
    switch (slot.state) {
        case SlotState::Free:
            return {};
        case SlotState::Queued:
        case SlotState::Running:
            return {.status = PathQueryStatus::Pending};
        case SlotState::Done:
            break;
    }
    if (!slot.found) {
        return {.status = PathQueryStatus::NotFound};
    }
    return {.status = PathQueryStatus::Found, .waypoints = slot.waypoints};
}

void NavMeshPathQueue::update(std::shared_ptr<const NavMesh> mesh, JobSystem* jobs) {
    if (m_running) {
        if (!m_group.isDone()) {
            return; // results stay readable, and searches wait, until the batch is done
        }
        expireDone();
        takeBatch();
    } else {
        expireDone();
    }
    if (m_queued.empty()) {
        return;
    }
    m_mesh = std::move(mesh);
    startBatch(jobs);
    if (!m_running) {
        takeBatch(); // ran here: its results are ready at once
    }
}

void NavMeshPathQueue::wait() {
    if (m_running) {
        if (!m_group.isDone()) {
            m_jobs->wait(m_group);
        }
        takeBatch();
    }
}

usize NavMeshPathQueue::pending() const noexcept {
    return m_queued.size() + (m_running ? m_batchSize : 0);
}

void NavMeshPathQueue::startBatch(JobSystem* jobs) {
    const usize count =
        m_config.maxBatch == 0 ? m_queued.size() : std::min(m_queued.size(), m_config.maxBatch);
    if (m_batch.size() < count) {
        m_batch.resize(count);
    }
    for (usize i = 0; i < count; ++i) {
        Slot& slot = m_slots[m_queued[i]];
        slot.state = SlotState::Running;
        Search& search = m_batch[i];
        search.slot = m_queued[i];
        search.from = slot.from;
        search.to = slot.to;
        search.options = slot.options;
    }
    m_queued.erase(m_queued.begin(), m_queued.begin() + static_cast<std::ptrdiff_t>(count));
    m_batchSize = count;

    const usize workers = jobs != nullptr ? jobs->workerCount() : 0;
    // One job per thread that can run one, each with its own finder, taking every jobCount-th search.
    const usize jobCount = std::max<usize>(1, std::min(workers + 1, count));
    if (m_finders.size() < jobCount) {
        m_finders.resize(jobCount);
    }
    if (workers == 0) {
        runBatch(0, 1, m_finders[0]);
        return;
    }
    m_jobs = jobs;
    m_running = true;
    for (usize job = 0; job < jobCount; ++job) {
        jobs->submit(m_group, [this, job, jobCount] { runBatch(job, jobCount, m_finders[job]); });
    }
}

void NavMeshPathQueue::runBatch(usize first, usize stride, NavMeshPathFinder& finder) {
    for (usize i = first; i < m_batchSize; i += stride) {
        Search& search = m_batch[i];
        search.found = finder.find(*m_mesh, search.from, search.to, search.waypoints, search.options);
    }
}

void NavMeshPathQueue::takeBatch() {
    for (usize i = 0; i < m_batchSize; ++i) {
        Search& search = m_batch[i];
        Slot& slot = m_slots[search.slot];
        // The two vectors trade places, so both keep their memory for the next use.
        std::swap(slot.waypoints, search.waypoints);
        slot.found = search.found;
        slot.state = SlotState::Done;
        m_done.push_back(search.slot);
    }
    m_finished += m_batchSize;
    m_running = false;
}

void NavMeshPathQueue::expireDone() {
    for (const u32 index : m_done) {
        m_slots[index].state = SlotState::Free;
        m_free.push_back(index);
    }
    m_done.clear();
}

} // namespace teserra::scene
