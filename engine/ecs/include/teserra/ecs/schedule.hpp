#pragma once

// Systems in phases, ordered and with declared access (docs/architecture/ecs.md#systems-and-scheduling).

#include <teserra/core/job_system.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/commands.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/world.hpp>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {

/// The phases of a frame, in the order the App runs them: Startup once, then every frame PreUpdate,
/// FixedUpdate once per fixed step (zero or more times), Update, PostUpdate, Extract (render extraction),
/// and Last after rendering.
enum class Phase : u8 {
    Startup,
    PreUpdate,
    FixedUpdate,
    Update,
    PostUpdate,
    Extract,
    Last
};

/// How many phases a Schedule has.
inline constexpr usize kPhaseCount = 7;

/// The name of `phase`, e.g. "Update".
[[nodiscard]] std::string_view phaseName(Phase phase) noexcept;

class Schedule;

/// Configures a system right after Schedule::add(): its data access and its order in the phase. Every
/// function returns *this, for chaining.
class SystemConfig {
public:
    /// The system reads components T (views with const T, or T excluded).
    template <Component T>
    SystemConfig& reads() {
        SystemAccess::insert(access().componentReads, typeKey<T>());
        addPool(&ensurePool<T>);
        return *this;
    }
    /// The system writes components T (views with T); implies reads<T>().
    template <Component T>
    SystemConfig& writes() {
        SystemAccess::insert(access().componentWrites, typeKey<T>());
        addPool(&ensurePool<T>);
        return *this;
    }
    /// Declares that the system reads resource T (SystemContext::resource<const T>()).
    template <Resource T>
    SystemConfig& readsResource() {
        SystemAccess::insert(access().resourceReads, typeKey<T>());
        return *this;
    }
    /// Implies readsResource<T>().
    template <Resource T>
    SystemConfig& writesResource() {
        SystemAccess::insert(access().resourceWrites, typeKey<T>());
        return *this;
    }

    /// The system reads events T (SystemContext::readEvents<T>()): readsResource<Events<T>>().
    template <typename T>
    SystemConfig& readsEvents() {
        return readsResource<Events<T>>();
    }
    /// The system sends events T (SystemContext::sendEvent()): writesResource<Events<T>>().
    template <typename T>
    SystemConfig& sendsEvents() {
        return writesResource<Events<T>>();
    }

    /// Lets the system run on a worker thread, at the same time as the other parallel systems of its phase
    /// whose declared access does not conflict with its own (docs/architecture/threading.md). The system
    /// promises to touch only what it declared and thread-safe services: no main-thread services (audio,
    /// loading assets, the App), and no commands().create() (asserted). Its other commands are applied after
    /// the phase in the order the systems are listed, as without .parallel(). Systems without it run alone,
    /// on the main thread.
    SystemConfig& parallel();

    /// Says that the system only shows the world: it derives what is laid out and drawn (transforms, layout,
    /// extraction) and changes nothing that a scene file holds. Such systems also run while the schedule is
    /// setDisplayOnly(), as in an editor.
    SystemConfig& display();

    /// Runs before the system `name` of the same phase.
    SystemConfig& before(std::string_view name);
    /// Runs after the system `name` of the same phase.
    SystemConfig& after(std::string_view name);

private:
    friend class Schedule;
    SystemConfig(Schedule& schedule, usize index) noexcept
        : m_schedule(&schedule), m_index(index) {}

    [[nodiscard]] SystemAccess& access();
    void addPool(void (*ensure)(World& world));

    template <Component T>
    static void ensurePool(World& world) {
        static_cast<void>(world.pool<T>());
    }

    Schedule* m_schedule;
    usize m_index;
};

/// Systems grouped by phase. Within a phase, systems run in registration order, adjusted by before()/after();
/// cycles and unknown names are configuration errors (build()). Each system declares what it reads and
/// writes, and SystemContext asserts on anything else in debug builds. Structural changes go through
/// commands, applied after each phase (after each FixedUpdate step), in the order the systems run.
///
/// With a job system (setJobSystem()), consecutive systems marked parallel() whose access does not conflict
/// (one writes what another reads or writes) and that are not ordered against each other form a wave and run
/// at the same time on the workers and the main thread; the world ends the phase in the same state as when
/// they run one by one. Every other system runs alone on the calling thread.
///
///     schedule.add(Phase::Update, "player_movement", playerMovement)
///         .reads<Player>().writes<Transform>().readsResource<Time>()
///         .after("input_mapping");
///     schedule.run(Phase::Update, world);
class Schedule {
public:
    /// A system: any callable taking the SystemContext of its run.
    using SystemFunction = std::function<void(SystemContext& context)>;

    Schedule();
    ~Schedule();

    Schedule(const Schedule&) = delete;
    Schedule& operator=(const Schedule&) = delete;
    Schedule(Schedule&&) = delete;
    Schedule& operator=(Schedule&&) = delete;

    /// Adds a system to `phase`. Names are unique in the schedule (asserted). Not while the schedule runs
    /// (asserted).
    SystemConfig add(Phase phase, std::string name, SystemFunction function);

    /// Orders every phase. Fails if constraints form a cycle (naming two systems on it) or name a system
    /// that is not in the same phase.
    [[nodiscard]] Result<void> build();

    /// Runs the systems of `phase` on `world` in order, then applies their commands. Builds first if
    /// systems were added; a build error asserts, and with assertions off it is logged once and the phase
    /// runs in registration order. `world` must outlive the schedule or the next run on another world.
    void run(Phase phase, World& world);

    /// The names of the systems of `phase` in the order they run. Builds first, like run().
    [[nodiscard]] std::vector<std::string_view> order(Phase phase);

    /// The waves of `phase`: groups of systems that run at the same time with a job system, in order. A
    /// system without parallel() is a wave of its own. Builds first, like run().
    [[nodiscard]] std::vector<std::vector<std::string_view>> waves(Phase phase);

    /// The job system that runs parallel waves, or nullptr (the default) to run every system on the calling
    /// thread. Not while the schedule runs (asserted). It must outlive the schedule or the next call.
    void setJobSystem(JobSystem* jobs);
    /// The job system that runs parallel waves, or nullptr.
    [[nodiscard]] JobSystem* jobSystem() const noexcept { return m_jobs; }

    /// Whether parallel waves run in parallel with a job system (true by default). false runs every system on
    /// the calling thread, in the same order: to rule threading out while debugging.
    void setParallel(bool enabled) noexcept { m_parallel = enabled; }
    /// Whether parallel waves run in parallel.
    [[nodiscard]] bool isParallel() const noexcept { return m_parallel; }

    /// Whether run() leaves out every system that is not SystemConfig::display(), so that the world is shown
    /// and not changed; for a tool that edits it. Off from the start.
    void setDisplayOnly(bool enabled) noexcept { m_displayOnly = enabled; }
    /// Whether only the systems that show the world run.
    [[nodiscard]] bool isDisplayOnly() const noexcept { return m_displayOnly; }

    /// How many systems the schedule has.
    [[nodiscard]] usize systemCount() const noexcept { return m_systems.size(); }

private:
    friend class SystemConfig;

    struct System {
        Phase phase = Phase::Update;
        std::string name;
        SystemFunction function;
        SystemAccess access{};
        std::vector<std::string> before{};
        std::vector<std::string> after{};
        EventCursors cursors{};
        bool parallel = false;
        bool display = false;
        // Creates the pools of the components the system declared, before it runs on a worker: views create
        // missing pools, which changes the world's pool table that other systems read.
        std::vector<void (*)(World&)> pools{};
        // The system's own commands, so systems of one wave record without sharing a buffer; applied in
        // order.
        std::unique_ptr<Commands> commands{};
    };

    void ensureBuilt();
    // Orders one phase into m_order; fails on cycles and unknown names.
    [[nodiscard]] Result<void> buildPhase(Phase phase);
    // Groups the ordered systems of `phase` into waves (m_waveStarts).
    void buildWaves(Phase phase);
    // Runs the systems order[first, last) of one wave at the same time on the job system.
    void runWave(const std::vector<usize>& order, usize first, usize last, World& world);
    // Whether systems `a` and `b` (indices) must not run at the same time: conflicting access or an order.
    [[nodiscard]] bool mustSerialize(usize a, usize b) const;
    // The commands of system `index` on `world`, recreated when the schedule runs another world.
    [[nodiscard]] Commands& commandsOf(usize index, World& world);
    // Runs system `index` on `world` with its own commands.
    void runSystem(usize index, World& world);

    std::vector<System> m_systems;
    std::array<std::vector<usize>, kPhaseCount> m_order{};
    // Per phase, where each wave starts in m_order; a wave ends where the next starts.
    std::array<std::vector<usize>, kPhaseCount> m_waveStarts{};
    bool m_dirty = false;
    bool m_running = false;
    bool m_parallel = true;
    bool m_displayOnly = false;
    JobSystem* m_jobs = nullptr;
};

} // namespace teserra::ecs
