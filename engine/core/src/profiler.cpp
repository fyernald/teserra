#include <teserra/core/profiler.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <functional>

namespace teserra {

// One thread's recording state. The zones are guarded by `mutex` (the thread appends, endFrame() collects);
// the depth is only touched by the thread itself.
struct Profiler::ThreadState {
    u16 index = 0;
    std::string name;
    std::mutex mutex;
    std::vector<ProfileZone> zones;
    u16 depth = 0;
};

namespace {

// The calling thread's state in the profiler; owned by the profiler.
thread_local Profiler::ThreadState* currentState = nullptr;

} // namespace

Profiler::Profiler() {
    // The name table is allocated once, here: interning never allocates.
    m_names.reserve(kMaxNames);
    m_names.emplace_back(); // ID 0: no name
    m_nameText.resize(kNameTextCapacity);
    m_nameIndex.assign(kNameBuckets, 0);
    configure({});
}

Profiler::~Profiler() = default;

Profiler& Profiler::instance() {
    static Profiler profiler;
    return profiler;
}

u64 Profiler::now() noexcept {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
}

void Profiler::configure(const ProfilerConfig& config) {
    TESERRA_ASSERT(config.historyFrames > 0 && config.zoneCapacity > 0 && config.threadZoneCapacity > 0,
                   "ProfilerConfig sizes must not be 0");
    m_config = config;
    m_config.historyFrames = std::max<u32>(m_config.historyFrames, 1);
    m_config.zoneCapacity = std::max<u32>(m_config.zoneCapacity, 1);
    m_config.threadZoneCapacity = std::max<u32>(m_config.threadZoneCapacity, 1);
    m_frames.clear();
    m_frames.resize(m_config.historyFrames);
    for (ProfileFrame& frame : m_frames) {
        frame.gpuZones.reserve(kMaxGpuZones);
    }
    m_zones.assign(m_config.zoneCapacity, ProfileZone{});
    {
        const std::lock_guard threadsLock(m_threadsMutex);
        for (const std::unique_ptr<ThreadState>& state : m_threads) {
            const std::lock_guard lock(state->mutex);
            state->zones.clear();
            state->zones.shrink_to_fit();
            state->zones.reserve(m_config.threadZoneCapacity);
        }
    }
    m_dropped.store(0, std::memory_order_relaxed);
    reset();
}

void Profiler::reset() {
    for (ProfileFrame& frame : m_frames) {
        frame.zoneCount = 0;
        frame.gpuZones.clear();
    }
    m_zoneHead = 0;
    m_newest = 0;
    m_count = 0;
    m_nextIndex = 0;
    m_frameStartNs = now();
    const std::lock_guard threadsLock(m_threadsMutex);
    for (const std::unique_ptr<ThreadState>& state : m_threads) {
        const std::lock_guard lock(state->mutex);
        state->zones.clear();
    }
}

void Profiler::endFrame() {
    const u64 end = now();
    const u16 mainThread = currentThread().index; // before the lock, which a new thread takes
    const std::lock_guard threadsLock(m_threadsMutex);
    if (m_paused) {
        for (const std::unique_ptr<ThreadState>& state : m_threads) {
            const std::lock_guard lock(state->mutex);
            state->zones.clear();
        }
        m_frameStartNs = end;
        return;
    }
    // Count the zones first, so the frame's zones can be placed contiguously in the ring.
    usize total = 0;
    for (const std::unique_ptr<ThreadState>& state : m_threads) {
        const std::lock_guard lock(state->mutex);
        total += state->zones.size();
    }
    const usize capacity = m_zones.size();
    total = std::min(total, capacity);
    u64 first = m_zoneHead;
    if ((first % capacity) + total > capacity) {
        first += capacity - (first % capacity); // skip the tail: a frame's zones never wrap
    }
    const u64 head = first + total;

    m_newest = m_count == 0 ? 0 : (m_newest + 1) % m_frames.size();
    m_count = std::min(m_count + 1, m_frames.size());
    // Older frames whose zones the new ones overwrite leave the history.
    while (m_count > 1) {
        const ProfileFrame& oldest = *frame(m_count - 1);
        if (oldest.firstZone + capacity >= head) {
            break;
        }
        --m_count;
    }
    ProfileFrame& current = m_frames[m_newest];
    current.index = m_nextIndex++;
    current.startNs = m_frameStartNs;
    current.endNs = end;
    current.firstZone = first;
    current.zoneCount = 0;
    current.mainThread = mainThread;
    current.gpuZones.clear();
    ProfileZone* const out = m_zones.data() + (first % capacity);
    for (const std::unique_ptr<ThreadState>& state : m_threads) {
        const std::lock_guard lock(state->mutex);
        const usize take = std::min(state->zones.size(), total - current.zoneCount);
        std::copy_n(state->zones.begin(), take, out + current.zoneCount);
        current.zoneCount += static_cast<u32>(take);
        state->zones.clear();
    }
    m_zoneHead = first + current.zoneCount;
    m_frameStartNs = end;
}

const ProfileFrame* Profiler::frame(usize age) const noexcept {
    if (age >= m_count) {
        return nullptr;
    }
    return &m_frames[(m_newest + m_frames.size() - age) % m_frames.size()];
}

std::span<const ProfileZone> Profiler::zones(const ProfileFrame& source) const noexcept {
    if (m_zones.empty() || source.zoneCount == 0) {
        return {};
    }
    return {m_zones.data() + (source.firstZone % m_zones.size()), source.zoneCount};
}

ProfileFrame* Profiler::frameByIndex(u64 index) noexcept {
    for (usize age = 0; age < m_count; ++age) {
        ProfileFrame& candidate = m_frames[(m_newest + m_frames.size() - age) % m_frames.size()];
        if (candidate.index == index) {
            return &candidate;
        }
    }
    return nullptr;
}

u32 Profiler::internLocked(std::string_view text, bool copy) {
    if (text.empty()) {
        return 0;
    }
    // Open addressing on the name's hash; IDs are stored + 0, so 0 marks an empty bucket.
    usize bucket = std::hash<std::string_view>{}(text) & (kNameBuckets - 1);
    for (usize probe = 0; probe < kNameBuckets; ++probe, bucket = (bucket + 1) & (kNameBuckets - 1)) {
        const u32 id = m_nameIndex[bucket];
        if (id == 0) {
            if (m_names.size() == kMaxNames) {
                return 0; // the table is full: the zone is recorded without a name
            }
            std::string_view stored = text;
            if (copy) {
                if (m_nameTextUsed + text.size() > m_nameText.size()) {
                    return 0;
                }
                char* const destination = m_nameText.data() + m_nameTextUsed;
                std::copy(text.begin(), text.end(), destination);
                m_nameTextUsed += text.size();
                stored = std::string_view(destination, text.size());
            }
            m_names.push_back(stored); // within the capacity reserved by the constructor
            m_nameIndex[bucket] = static_cast<u32>(m_names.size() - 1);
            return m_nameIndex[bucket];
        }
        if (m_names[id] == text) {
            return id;
        }
    }
    return 0;
}

u32 Profiler::intern(std::string_view text) {
    const std::lock_guard lock(m_namesMutex);
    return internLocked(text, /*copy=*/true);
}

u32 Profiler::internLiteral(const char* literal) {
    const std::lock_guard lock(m_namesMutex);
    return internLocked(literal, /*copy=*/false);
}

std::string_view Profiler::name(u32 id) const {
    const std::lock_guard lock(m_namesMutex);
    return id < m_names.size() ? m_names[id] : std::string_view{};
}

Profiler::ThreadState& Profiler::currentThread() {
    if (currentState == nullptr) {
        const std::lock_guard lock(m_threadsMutex);
        auto state = std::make_unique<ThreadState>();
        state->index = static_cast<u16>(m_threads.size());
        state->zones.reserve(m_config.threadZoneCapacity);
        currentState = state.get();
        m_threads.push_back(std::move(state));
    }
    return *currentState;
}

void Profiler::setThreadName(std::string_view text) {
    ThreadState& state = currentThread();
    const std::lock_guard lock(m_threadsMutex);
    state.name = text;
}

u16 Profiler::threadCount() const {
    const std::lock_guard lock(m_threadsMutex);
    return static_cast<u16>(m_threads.size());
}

std::string Profiler::threadName(u16 thread) const {
    if (thread == kGpuThread) {
        return "GPU";
    }
    const std::lock_guard lock(m_threadsMutex);
    if (thread < m_threads.size() && !m_threads[thread]->name.empty()) {
        return m_threads[thread]->name;
    }
    return std::format("Thread {}", thread);
}

// Recording allocates only when a thread records its first zone; std::bad_alloc then ends the program, as it
// does everywhere in the engine. The same holds for endZone() and ProfileScope below.
// NOLINTNEXTLINE(bugprone-exception-escape)
Profiler::ThreadState* Profiler::beginZone() noexcept {
    if (!isRecording()) {
        return nullptr;
    }
    ThreadState& state = currentThread();
    ++state.depth;
    return &state;
}

// NOLINTNEXTLINE(bugprone-exception-escape)
void Profiler::endZone(ThreadState& state, u32 nameId, u64 startNs) noexcept {
    const u64 end = now();
    --state.depth;
    const std::lock_guard lock(state.mutex);
    if (state.zones.size() == state.zones.capacity()) {
        m_dropped.fetch_add(1,
                            std::memory_order_relaxed); // full until the next endFrame(): never allocate here
        return;
    }
    state.zones.push_back(ProfileZone{
        .startNs = startNs, .endNs = end, .name = nameId, .depth = state.depth, .thread = state.index});
}

// NOLINTNEXTLINE(bugprone-exception-escape)
ProfileScope::ProfileScope(u32 name) noexcept
    : m_state(Profiler::instance().beginZone()), m_name(name) {
    if (m_state != nullptr) {
        m_startNs = Profiler::now();
    }
}

// NOLINTNEXTLINE(bugprone-exception-escape)
ProfileScope::ProfileScope(std::string_view name) noexcept
    : m_state(Profiler::instance().beginZone()) {
    if (m_state != nullptr) {
        m_name = Profiler::instance().intern(name);
        m_startNs = Profiler::now();
    }
}

// NOLINTNEXTLINE(bugprone-exception-escape)
ProfileScope::~ProfileScope() {
    if (m_state != nullptr) {
        Profiler::instance().endZone(*m_state, m_name, m_startNs);
    }
}

} // namespace teserra
