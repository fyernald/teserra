#include <teserra/ecs/schedule.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>

#include <algorithm>
#include <utility>

namespace teserra::ecs {

std::string_view phaseName(Phase phase) noexcept {
    switch (phase) {
        case Phase::Startup:
            return "Startup";
        case Phase::PreUpdate:
            return "PreUpdate";
        case Phase::FixedUpdate:
            return "FixedUpdate";
        case Phase::Update:
            return "Update";
        case Phase::PostUpdate:
            return "PostUpdate";
        case Phase::Extract:
            return "Extract";
        case Phase::Last:
            return "Last";
    }
    return "Unknown";
}

SystemConfig& SystemConfig::before(std::string_view name) {
    m_schedule->m_systems[m_index].before.emplace_back(name);
    m_schedule->m_dirty = true;
    return *this;
}

SystemConfig& SystemConfig::after(std::string_view name) {
    m_schedule->m_systems[m_index].after.emplace_back(name);
    m_schedule->m_dirty = true;
    return *this;
}

SystemConfig& SystemConfig::parallel() {
    m_schedule->m_systems[m_index].parallel = true;
    m_schedule->m_dirty = true;
    return *this;
}

SystemConfig& SystemConfig::display() {
    m_schedule->m_systems[m_index].display = true;
    return *this;
}

SystemAccess& SystemConfig::access() {
    return m_schedule->m_systems[m_index].access;
}

void SystemConfig::addPool(void (*ensure)(World& world)) {
    std::vector<void (*)(World&)>& pools = m_schedule->m_systems[m_index].pools;
    if (std::ranges::find(pools, ensure) == pools.end()) {
        pools.push_back(ensure);
    }
}

Schedule::Schedule() = default;
Schedule::~Schedule() = default;

SystemConfig Schedule::add(Phase phase, std::string name, SystemFunction function) {
    TESERRA_ASSERT(!m_running, "Schedule::add() while the schedule runs");
    TESERRA_ASSERT(std::ranges::none_of(m_systems, [&](const System& system) { return system.name == name; }),
                   "A system named '{}' already exists", name);
    m_systems.push_back({.phase = phase,
                         .name = std::move(name),
                         .function = std::move(function),
                         .access = {},
                         .before = {},
                         .after = {},
                         .cursors = {},
                         .parallel = false,
                         .display = false,
                         .pools = {},
                         .commands = {}});
    m_dirty = true;
    return {*this, m_systems.size() - 1};
}

Result<void> Schedule::build() {
    for (usize phase = 0; phase < kPhaseCount; ++phase) {
        if (Result<void> built = buildPhase(static_cast<Phase>(phase)); !built) {
            return built;
        }
    }
    m_dirty = false;
    return {};
}

Result<void> Schedule::buildPhase(Phase phase) {
    // The phase's systems in registration order; positions below index into `members`.
    std::vector<usize> members;
    for (usize index = 0; index < m_systems.size(); ++index) {
        if (m_systems[index].phase == phase) {
            members.push_back(index);
        }
    }
    const auto positionOf = [&](std::string_view name) -> usize {
        const auto found =
            std::ranges::find_if(members, [&](usize index) { return m_systems[index].name == name; });
        return static_cast<usize>(found - members.begin());
    };

    // successors[a] holds b and predecessors[b] holds a for every "a runs before b".
    std::vector<std::vector<usize>> successors(members.size());
    std::vector<std::vector<usize>> predecessors(members.size());
    std::vector<usize> predecessorCount(members.size(), 0);
    for (usize position = 0; position < members.size(); ++position) {
        const System& system = m_systems[members[position]];
        const auto link = [&](usize from, usize to) {
            successors[from].push_back(to);
            predecessors[to].push_back(from);
            ++predecessorCount[to];
        };
        for (const std::string& name : system.before) {
            const usize other = positionOf(name);
            if (other == members.size()) {
                return fail(ErrorCode::InvalidArgument, Module::Ecs,
                            "System '{}' in {} runs before '{}', which is not in that phase", system.name,
                            phaseName(phase), name);
            }
            link(position, other);
        }
        for (const std::string& name : system.after) {
            const usize other = positionOf(name);
            if (other == members.size()) {
                return fail(ErrorCode::InvalidArgument, Module::Ecs,
                            "System '{}' in {} runs after '{}', which is not in that phase", system.name,
                            phaseName(phase), name);
            }
            link(other, position);
        }
    }

    // Kahn's algorithm, always taking the earliest registered system that is ready, so that systems without
    // constraints keep their registration order.
    std::vector<usize> order;
    std::vector<bool> placed(members.size(), false);
    while (order.size() < members.size()) {
        usize next = members.size();
        for (usize position = 0; position < members.size(); ++position) {
            if (!placed[position] && predecessorCount[position] == 0) {
                next = position;
                break;
            }
        }
        if (next == members.size()) {
            // Every remaining system waits for another remaining one, so walking from one of them to a
            // remaining predecessor, again and again, must repeat a system: the walk has entered a cycle.
            // Name the last two systems of the walk, which are both on it. (Successors would not do: a system
            // after a cycle may have none left.)
            std::vector<bool> visited(members.size(), false);
            usize current = static_cast<usize>(std::ranges::find(placed, false) - placed.begin());
            usize previous = current;
            while (!visited[current]) {
                visited[current] = true;
                previous = current;
                current =
                    *std::ranges::find_if(predecessors[current], [&](usize from) { return !placed[from]; });
            }
            // `current` runs before `previous`.
            return fail(
                ErrorCode::InvalidArgument, Module::Ecs, "Systems '{}' and '{}' form an ordering cycle in {}",
                m_systems[members[current]].name, m_systems[members[previous]].name, phaseName(phase));
        }
        placed[next] = true;
        order.push_back(members[next]);
        for (const usize successor : successors[next]) {
            --predecessorCount[successor];
        }
    }
    m_order[static_cast<usize>(phase)] = std::move(order);
    buildWaves(phase);
    return {};
}

void Schedule::buildWaves(Phase phase) {
    // Greedy and in order: a parallel system joins the current wave unless it must not run with one of its
    // systems; anything else starts a new wave. Keeping the order means conflicting systems keep theirs.
    const std::vector<usize>& order = m_order[static_cast<usize>(phase)];
    std::vector<usize>& starts = m_waveStarts[static_cast<usize>(phase)];
    starts.clear();
    for (usize position = 0; position < order.size(); ++position) {
        const usize system = order[position];
        bool joins =
            !starts.empty() && m_systems[system].parallel && m_systems[order[starts.back()]].parallel;
        for (usize member = joins ? starts.back() : position; joins && member < position; ++member) {
            joins = !mustSerialize(order[member], system);
        }
        if (!joins) {
            starts.push_back(position);
        }
    }
}

namespace {

// Whether the sorted key lists share a key.
[[nodiscard]] bool intersects(const std::vector<TypeKey>& a, const std::vector<TypeKey>& b) noexcept {
    auto first = a.begin();
    auto second = b.begin();
    while (first != a.end() && second != b.end()) {
        if (*first < *second) {
            ++first;
        } else if (*second < *first) {
            ++second;
        } else {
            return true;
        }
    }
    return false;
}

// Whether `writer` writes something `other` reads or writes.
[[nodiscard]] bool writesWhatOtherUses(const SystemAccess& writer, const SystemAccess& other) noexcept {
    return intersects(writer.componentWrites, other.componentReads) ||
           intersects(writer.componentWrites, other.componentWrites) ||
           intersects(writer.resourceWrites, other.resourceReads) ||
           intersects(writer.resourceWrites, other.resourceWrites);
}

} // namespace

bool Schedule::mustSerialize(usize a, usize b) const {
    const System& first = m_systems[a];
    const System& second = m_systems[b];
    const auto names = [](const std::vector<std::string>& list, const std::string& name) {
        return std::ranges::find(list, name) != list.end();
    };
    return writesWhatOtherUses(first.access, second.access) ||
           writesWhatOtherUses(second.access, first.access) || names(first.before, second.name) ||
           names(first.after, second.name) || names(second.before, first.name) ||
           names(second.after, first.name);
}

void Schedule::ensureBuilt() {
    if (!m_dirty) {
        return;
    }
    if (Result<void> built = build(); !built) {
        TESERRA_ASSERT(false, "{}", built.error().message);
        TESERRA_LOG_ERROR(LogCategory::Ecs, "{}; running systems in registration order",
                          built.error().message);
        for (usize phase = 0; phase < kPhaseCount; ++phase) {
            m_order[phase].clear();
        }
        for (usize index = 0; index < m_systems.size(); ++index) {
            m_order[static_cast<usize>(m_systems[index].phase)].push_back(index);
        }
        for (usize phase = 0; phase < kPhaseCount; ++phase) {
            buildWaves(static_cast<Phase>(phase));
        }
        m_dirty = false;
    }
}

Commands& Schedule::commandsOf(usize index, World& world) {
    std::unique_ptr<Commands>& commands = m_systems[index].commands;
    if (!commands || &commands->world() != &world) {
        commands = std::make_unique<Commands>(world);
    }
    return *commands;
}

void Schedule::runSystem(usize index, World& world) {
    System& system = m_systems[index];
    if (m_displayOnly && !system.display) {
        return;
    }
    TESERRA_PROFILE_SCOPE_DYNAMIC(std::string_view(system.name));
    SystemContext context(world, *system.commands, system.name, system.access, &system.cursors, m_jobs);
    system.function(context);
}

void Schedule::setJobSystem(JobSystem* jobs) {
    TESERRA_ASSERT(!m_running, "Schedule::setJobSystem() while the schedule runs");
    m_jobs = jobs;
}

void Schedule::run(Phase phase, World& world) {
    TESERRA_ASSERT(!m_running, "Schedule::run() inside a system of the same schedule");
    ensureBuilt();
    // Reset also when a system throws (test assert handlers do).
    class RunningScope {
    public:
        explicit RunningScope(bool& running) noexcept
            : m_flag(running) {
            m_flag = true;
        }
        RunningScope(const RunningScope&) = delete;
        RunningScope& operator=(const RunningScope&) = delete;
        RunningScope(RunningScope&&) = delete;
        RunningScope& operator=(RunningScope&&) = delete;
        ~RunningScope() { m_flag = false; }

    private:
        bool& m_flag;
    } scope(m_running);

    const std::vector<usize>& order = m_order[static_cast<usize>(phase)];
    for (const usize index : order) {
        static_cast<void>(commandsOf(index, world));
    }
    const std::vector<usize>& starts = m_waveStarts[static_cast<usize>(phase)];
    const bool parallel = m_parallel && m_jobs != nullptr;
    for (usize wave = 0; wave < starts.size(); ++wave) {
        const usize first = starts[wave];
        const usize last = wave + 1 < starts.size() ? starts[wave + 1] : order.size();
        if (!parallel || last - first == 1) {
            for (usize position = first; position < last; ++position) {
                runSystem(order[position], world);
            }
            continue;
        }
        runWave(order, first, last, world);
    }

    TESERRA_PROFILE_SCOPE("Commands");
    for (const usize index : order) {
        m_systems[index].commands->apply(); // the sync point, in the order the systems are listed
    }
}

void Schedule::runWave(const std::vector<usize>& order, usize first, usize last, World& world) {
    TESERRA_PROFILE_SCOPE("Parallel systems");
    // Views create the pools they need; create them now, so the systems only read the pool table.
    for (usize position = first; position < last; ++position) {
        for (void (*const ensure)(World&) : m_systems[order[position]].pools) {
            ensure(world);
        }
    }
    // Cleared also when a system throws.
    class ParallelScope {
    public:
        explicit ParallelScope(World& target) noexcept
            : m_world(target) {
            m_world.m_parallelSystems = true;
        }
        ParallelScope(const ParallelScope&) = delete;
        ParallelScope& operator=(const ParallelScope&) = delete;
        ParallelScope(ParallelScope&&) = delete;
        ParallelScope& operator=(ParallelScope&&) = delete;
        ~ParallelScope() { m_world.m_parallelSystems = false; }

    private:
        World& m_world;
    } parallelScope(world);
    WaitGroup group;
    for (usize position = first + 1; position < last; ++position) {
        const usize index = order[position];
        m_jobs->submit(group, [this, &world, index] { runSystem(index, world); });
    }
    runSystem(order[first], world); // the calling thread takes the first, then helps with the rest
    m_jobs->wait(group);
}

std::vector<std::string_view> Schedule::order(Phase phase) {
    ensureBuilt();
    std::vector<std::string_view> names;
    for (const usize index : m_order[static_cast<usize>(phase)]) {
        names.emplace_back(m_systems[index].name);
    }
    return names;
}

std::vector<std::vector<std::string_view>> Schedule::waves(Phase phase) {
    ensureBuilt();
    const std::vector<usize>& order = m_order[static_cast<usize>(phase)];
    const std::vector<usize>& starts = m_waveStarts[static_cast<usize>(phase)];
    std::vector<std::vector<std::string_view>> result;
    for (usize wave = 0; wave < starts.size(); ++wave) {
        const usize last = wave + 1 < starts.size() ? starts[wave + 1] : order.size();
        std::vector<std::string_view>& names = result.emplace_back();
        for (usize position = starts[wave]; position < last; ++position) {
            names.emplace_back(m_systems[order[position]].name);
        }
    }
    return result;
}

} // namespace teserra::ecs
