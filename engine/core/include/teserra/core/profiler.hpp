#pragma once

// The engine's own CPU profiler (#369, ADR-0030): the TESERRA_PROFILE_* macros of <teserra/core/profile.hpp>
// record zones into it on every thread, the App ends a profiler frame once per main loop iteration, and the
// debug UI's Profiler window draws the last frames. Tracy (ADR-0023) still gets the same zones in profile
// builds.
//
//   { TESERRA_PROFILE_SCOPE("Sort sprites"); ... }             // a zone on the calling thread
//   Profiler& profiler = Profiler::instance();
//   profiler.endFrame();                                        // the App does it after presenting
//   const ProfileFrame* last = profiler.frame(0);               // the newest finished frame
//   for (const ProfileZone& zone : profiler.zones(*last)) { ... }
//
// Threads: every thread records into its own buffer, guarded by its own std::mutex (taken with
// std::lock_guard when a zone ends and when endFrame() collects it, so the lock is almost never contended);
// the list of threads and the name table have one std::mutex each. endFrame(), configure(), reset() and
// reading frames happen on one thread (the App's main thread). All memory is allocated by configure() (and
// once per new thread): the frames' zones live in one ring of ProfilerConfig::zoneCapacity zones, and the
// oldest frames leave the history when their zones are overwritten; a thread that records more than
// threadZoneCapacity zones in one frame drops the rest (droppedZones()). So recording never allocates, with
// or without anyone calling endFrame().

#include <teserra/core/types.hpp>

#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra {

/// The name of the zone around the call that waits for the display when vsync is on (#425), which every RHI
/// backend records with TESERRA_PROFILE_VSYNC_WAIT() (<teserra/core/profile.hpp>). The Profiler window marks
/// it and leaves it out of the frame's CPU time.
inline constexpr std::string_view kVsyncWaitZoneName = "Vsync wait";

/// A timed scope on one thread, or a GPU pass on the GPU lane (thread kGpuThread).
struct ProfileZone {
    /// When it started, in nanoseconds of the profiler's clock (Profiler::now()).
    u64 startNs = 0;
    /// When it ended, in nanoseconds of the profiler's clock.
    u64 endNs = 0;
    /// The zone's name in the name table (Profiler::name()).
    u32 name = 0;
    /// Nesting depth on its thread: 0 for an outermost zone.
    u16 depth = 0;
    /// The thread that recorded it (Profiler::threadName()), or kGpuThread.
    u16 thread = 0;

    /// How long it took, in nanoseconds.
    [[nodiscard]] u64 durationNs() const noexcept { return endNs - startNs; }
};

/// One frame of the profiler's history: the zones that ended between the previous endFrame() and this one.
struct ProfileFrame {
    /// Counts frames since the profiler started (or since reset()).
    u64 index = 0;
    /// When the frame started, in nanoseconds of the profiler's clock.
    u64 startNs = 0;
    /// When the frame ended, in nanoseconds of the profiler's clock.
    u64 endNs = 0;
    /// Where its CPU zones are in the profiler's zone ring: read them with Profiler::zones(). Grouped by
    /// thread in the order the threads first recorded; on one thread, in the order the zones ended (inner
    /// zones first).
    u64 firstZone = 0;
    /// How many CPU zones the frame has, from `firstZone` on.
    u32 zoneCount = 0;
    /// The thread that ended the frame (Profiler::endFrame()): the App's main thread, whose zones make up its
    /// frame time.
    u16 mainThread = 0;
    /// GPU zones of this frame, added later when their timestamps are read (#371); at most kMaxGpuZones.
    std::vector<ProfileZone> gpuZones;

    /// How long the frame took, in nanoseconds.
    [[nodiscard]] u64 durationNs() const noexcept { return endNs - startNs; }
};

/// The sizes of the profiler's history, for Profiler::configure().
struct ProfilerConfig {
    /// Frames kept in the history ring, at most.
    u32 historyFrames = 300;
    /// CPU zones kept for all frames together (24 bytes each): frames leave the history early when busy
    /// frames fill it.
    u32 zoneCapacity = u32{1} << 18;
    /// Zones one thread can record in one frame; more are dropped and counted.
    u32 threadZoneCapacity = 8192;
};

/// The process's CPU profiler. One instance (instance()), because zones come from any code on any thread.
class Profiler {
public:
    /// The thread index of GPU zones.
    static constexpr u16 kGpuThread = 0xFFFF;
    /// GPU zones a frame keeps.
    static constexpr usize kMaxGpuZones = 128;

    /// The process's profiler.
    [[nodiscard]] static Profiler& instance();

    /// The profiler's clock: steady, in nanoseconds.
    [[nodiscard]] static u64 now() noexcept;

    /// Whether zones are recorded (on by default). Off, a zone costs one atomic load.
    void setRecording(bool recording) noexcept { m_recording.store(recording, std::memory_order_relaxed); }
    /// Whether zones are being recorded.
    [[nodiscard]] bool isRecording() const noexcept { return m_recording.load(std::memory_order_relaxed); }

    /// While paused, endFrame() drops the frame's zones instead of adding a frame, so the history stays as it
    /// was for reading.
    void setPaused(bool paused) noexcept { m_paused = paused; }
    /// Whether the history is paused.
    [[nodiscard]] bool isPaused() const noexcept { return m_paused; }

    /// Sets the history size and clears it. On the reading thread, while no zone is open on another thread.
    void configure(const ProfilerConfig& config);
    /// Clears the history and the zones not collected yet; keeps threads, names and memory.
    void reset();

    /// Ends the current frame: collects every thread's zones into the next history slot (or drops them while
    /// paused). Once per main loop iteration, on the reading thread.
    void endFrame();

    /// Finished frames in the history, at most ProfilerConfig::historyFrames.
    [[nodiscard]] usize frameCount() const noexcept { return m_count; }
    /// The frame `age` frames before the newest (0 = the newest), or nullptr past frameCount().
    [[nodiscard]] const ProfileFrame* frame(usize age) const noexcept;
    /// The frame with ProfileFrame::index `index` if it is still in the history, or nullptr.
    [[nodiscard]] ProfileFrame* frameByIndex(u64 index) noexcept;
    /// The CPU zones of `frame`, a frame of this profiler's history.
    [[nodiscard]] std::span<const ProfileZone> zones(const ProfileFrame& frame) const noexcept;
    /// Zones dropped since configure() because a thread recorded more than threadZoneCapacity in one frame.
    [[nodiscard]] u64 droppedZones() const noexcept { return m_dropped.load(std::memory_order_relaxed); }
    /// The index the frame being recorded now will get.
    [[nodiscard]] u64 currentFrameIndex() const noexcept { return m_nextIndex; }

    /// The ID of `name` in the name table, copied in if new. Thread-safe, and never allocates: the table
    /// holds kMaxNames names and kNameTextCapacity bytes of copied text, and a name past that gets ID 0 (no
    /// name).
    [[nodiscard]] u32 intern(std::string_view name);
    /// Like intern(), for a string with static storage, which is not copied. TESERRA_PROFILE_SCOPE calls it
    /// once per call site.
    [[nodiscard]] u32 internLiteral(const char* literal);
    /// The name with ID `id`; empty for an unknown ID. Thread-safe; the view stays valid while the profiler
    /// lives.
    [[nodiscard]] std::string_view name(u32 id) const;

    /// Names the calling thread in the profiler (its lane in the Profiler window).
    void setThreadName(std::string_view name);
    /// Threads that have recorded zones or have a name.
    [[nodiscard]] u16 threadCount() const;
    /// The name of thread `thread` ("GPU" for kGpuThread), or "Thread <n>" if it has none.
    [[nodiscard]] std::string threadName(u16 thread) const;

    /// What the profiler keeps for one thread; an implementation detail that ProfileScope passes along.
    struct ThreadState;
    /// Starts a zone on the calling thread; returns its thread state, or nullptr when not recording. For
    /// ProfileScope.
    [[nodiscard]] ThreadState* beginZone() noexcept;
    /// Ends the zone beginZone() started.
    void endZone(ThreadState& state, u32 name, u64 startNs) noexcept;

    /// The name table's limits.
    static constexpr usize kMaxNames = 4096;
    /// The bytes of text the table copies in, for names given to intern().
    static constexpr usize kNameTextCapacity = usize{128} * 1024;

    Profiler(const Profiler&) = delete;
    Profiler& operator=(const Profiler&) = delete;
    Profiler(Profiler&&) = delete;
    Profiler& operator=(Profiler&&) = delete;

private:
    Profiler();
    ~Profiler();

    [[nodiscard]] ThreadState& currentThread();
    // intern() with m_namesMutex held; `copy` copies the text into m_nameText.
    [[nodiscard]] u32 internLocked(std::string_view text, bool copy);
    static constexpr usize kNameBuckets = 8192; // a power of two, twice kMaxNames

    std::atomic<bool> m_recording{true};
    bool m_paused = false;

    // Every thread that ever recorded; owned here, so a thread's last zones outlive it.
    mutable std::mutex m_threadsMutex;
    std::vector<std::unique_ptr<ThreadState>> m_threads;

    // Interned names, guarded by m_namesMutex: views into string literals or into m_nameText, an
    // open-addressing index by content, all allocated by the constructor.
    mutable std::mutex m_namesMutex;
    std::vector<std::string_view> m_names;
    std::vector<char> m_nameText;
    usize m_nameTextUsed = 0;
    std::vector<u32> m_nameIndex;

    ProfilerConfig m_config;
    std::atomic<u64> m_dropped{0};
    // The zones of the frames in the history; frame zones are contiguous, at absolute positions (modulo the
    // size).
    std::vector<ProfileZone> m_zones;
    u64 m_zoneHead = 0; // absolute position of the next frame's first zone
    // The history ring: m_count frames ending at m_newest.
    std::vector<ProfileFrame> m_frames;
    usize m_newest = 0;
    usize m_count = 0;
    u64 m_nextIndex = 0;
    u64 m_frameStartNs = 0;
};

/// Times the enclosing scope on the calling thread: what TESERRA_PROFILE_SCOPE declares.
class ProfileScope {
public:
    /// A name already in the name table (Profiler::internLiteral()).
    explicit ProfileScope(u32 name) noexcept;
    /// Any name; looked up in the name table (copied in the first time).
    explicit ProfileScope(std::string_view name) noexcept;
    ~ProfileScope();

    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;
    ProfileScope(ProfileScope&&) = delete;
    ProfileScope& operator=(ProfileScope&&) = delete;

private:
    Profiler::ThreadState* m_state;
    u32 m_name = 0;
    u64 m_startNs = 0;
};

} // namespace teserra
