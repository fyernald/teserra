#include <teserra/scene/behavior_tree.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/job_system.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>
#include <utility>

namespace teserra::scene {

// ---- Blackboard ------------------------------------------------------------------------------------------

const Blackboard::Value* Blackboard::find(u32 key) const noexcept {
    for (usize index = 0; index < m_count; ++index) {
        if (m_entries[index].key == key) {
            return &m_entries[index].value;
        }
    }
    return nullptr;
}

bool Blackboard::setValue(u32 key, Value value) noexcept {
    for (usize index = 0; index < m_count; ++index) {
        if (m_entries[index].key == key) {
            m_entries[index].value = value;
            return true;
        }
    }
    if (m_count == kMaxEntries) {
        return false;
    }
    m_entries[m_count++] = {.key = key, .value = value};
    return true;
}

void Blackboard::erase(u32 key) noexcept {
    for (usize index = 0; index < m_count; ++index) {
        if (m_entries[index].key == key) {
            m_entries[index] = m_entries[m_count - 1];
            --m_count;
            return;
        }
    }
}

// ---- the builder -----------------------------------------------------------------------------------------

u32 BehaviorTreeBuilder::composite(BtNodeType type, std::span<const u32> children, BtParallelPolicy policy) {
    TESERRA_ASSERT(children.size() > 0, "a composite node needs a child");
    TESERRA_ASSERT(type != BtNodeType::Parallel || children.size() <= 32,
                   "a parallel node has at most 32 children");
    BtNode node{.type = type,
                .policy = policy,
                .firstChild = static_cast<u32>(m_children.size()),
                .childCount = static_cast<u32>(children.size())};
    for (const u32 child : children) {
        TESERRA_ASSERT(child < m_nodes.size(), "a child is a node that was made before its parent");
        m_children.push_back(child);
    }
    m_nodes.push_back(node);
    return static_cast<u32>(m_nodes.size() - 1);
}

u32 BehaviorTreeBuilder::decorator(BtNodeType type, u32 child, f32 value) {
    TESERRA_ASSERT(child < m_nodes.size(), "a child is a node that was made before its parent");
    const BtNode node{
        .type = type, .firstChild = static_cast<u32>(m_children.size()), .childCount = 1, .value = value};
    m_children.push_back(child);
    m_nodes.push_back(node);
    return static_cast<u32>(m_nodes.size() - 1);
}

u32 BehaviorTreeBuilder::sequence(std::initializer_list<u32> children) {
    return composite(BtNodeType::Sequence, std::span<const u32>(children.begin(), children.size()));
}

u32 BehaviorTreeBuilder::selector(std::initializer_list<u32> children) {
    return composite(BtNodeType::Selector, std::span<const u32>(children.begin(), children.size()));
}

u32 BehaviorTreeBuilder::reactiveSequence(std::initializer_list<u32> children) {
    return composite(BtNodeType::ReactiveSequence, std::span<const u32>(children.begin(), children.size()));
}

u32 BehaviorTreeBuilder::reactiveSelector(std::initializer_list<u32> children) {
    return composite(BtNodeType::ReactiveSelector, std::span<const u32>(children.begin(), children.size()));
}

u32 BehaviorTreeBuilder::parallel(std::initializer_list<u32> children, BtParallelPolicy policy) {
    return composite(BtNodeType::Parallel, std::span<const u32>(children.begin(), children.size()), policy);
}

u32 BehaviorTreeBuilder::utility(std::initializer_list<Scored> choices) {
    return utility(std::span<const Scored>(choices.begin(), choices.size()));
}

u32 BehaviorTreeBuilder::utility(std::span<const Scored> choices) {
    TESERRA_ASSERT(choices.size() > 0, "a utility node needs a choice");
    BtNode node{.type = BtNodeType::Utility,
                .firstChild = static_cast<u32>(m_children.size()),
                .childCount = static_cast<u32>(choices.size()),
                .firstScore = static_cast<u32>(m_scores.size())};
    for (const Scored& choice : choices) {
        TESERRA_ASSERT(choice.node < m_nodes.size(), "a child is a node that was made before its parent");
        TESERRA_ASSERT(choice.score != nullptr, "a choice needs a score function");
        m_children.push_back(choice.node);
        m_scores.push_back(choice.score);
    }
    m_nodes.push_back(node);
    return static_cast<u32>(m_nodes.size() - 1);
}

u32 BehaviorTreeBuilder::inverter(u32 child) {
    return decorator(BtNodeType::Inverter, child, 0.0F);
}

u32 BehaviorTreeBuilder::repeater(u32 child, u32 count) {
    return decorator(BtNodeType::Repeater, child, static_cast<f32>(count));
}

u32 BehaviorTreeBuilder::cooldown(u32 child, f32 seconds) {
    return decorator(BtNodeType::Cooldown, child, seconds);
}

u32 BehaviorTreeBuilder::wait(f32 seconds) {
    m_nodes.push_back({.type = BtNodeType::Wait, .value = seconds});
    return static_cast<u32>(m_nodes.size() - 1);
}

u32 BehaviorTreeBuilder::condition(BtCondition test) {
    TESERRA_ASSERT(test != nullptr, "a condition node needs a function");
    m_nodes.push_back({.type = BtNodeType::Condition, .condition = test});
    return static_cast<u32>(m_nodes.size() - 1);
}

u32 BehaviorTreeBuilder::action(BtAction task) {
    TESERRA_ASSERT(task != nullptr, "an action node needs a function");
    m_nodes.push_back({.type = BtNodeType::Action, .action = task});
    return static_cast<u32>(m_nodes.size() - 1);
}

BehaviorTreeDef BehaviorTreeBuilder::build(u32 root) const {
    TESERRA_ASSERT(root < m_nodes.size(), "the root of a tree is a node of the builder");
    BehaviorTreeDef def;
    def.m_nodes = m_nodes;
    def.m_children = m_children;
    def.m_scores = m_scores;
    def.m_root = root;
    return def;
}

// ---- BehaviorTree ----------------------------------------------------------------------------------------

std::vector<u32> BehaviorTree::runningNodes() const {
    std::vector<u32> running;
    for (usize index = 0; index < m_memory.size(); ++index) {
        if (m_memory[index].running) {
            running.push_back(static_cast<u32>(index));
        }
    }
    return running;
}

void BehaviorTree::reset() noexcept {
    for (BtNodeMemory& memory : m_memory) {
        memory = {};
    }
    m_last = BtStatus::Failure;
    m_time = 0.0;
}

// ---- ticking ---------------------------------------------------------------------------------------------

namespace {

struct Tick {
    const BehaviorTreeDef& def;
    std::vector<BtNodeMemory>& memory;
    BtContext& context;
    f64 time = 0.0;
    u32 stamp = 0;
};

BtStatus tickNode(Tick& tick, u32 index);

BtStatus tickChild(Tick& tick, const BtNode& node, u32 position) {
    return tickNode(tick, tick.def.children()[node.firstChild + position]);
}

// A sequence (`stopOn` Failure) or a selector (`stopOn` Success): the children in order from `start`, the
// first that is Running or ends the node decides; `reactive` nodes never remember where they were.
BtStatus tickOrdered(Tick& tick, const BtNode& node, BtNodeMemory& memory, BtStatus stopOn, bool reactive) {
    const u32 start = !reactive && memory.running ? memory.child : 0;
    for (u32 position = start; position < node.childCount; ++position) {
        const BtStatus status = tickChild(tick, node, position);
        if (status == BtStatus::Running) {
            memory.running = true;
            memory.child = position;
            return BtStatus::Running;
        }
        if (status == stopOn) {
            memory.running = false;
            return status;
        }
    }
    memory.running = false;
    return stopOn == BtStatus::Failure ? BtStatus::Success : BtStatus::Failure;
}

BtStatus tickParallel(Tick& tick, const BtNode& node, BtNodeMemory& memory) {
    const bool allSucceed = node.policy == BtParallelPolicy::AllSucceed;
    u32 succeeded = 0;
    u32 failed = 0;
    for (u32 position = 0; position < node.childCount; ++position) {
        const u32 bit = u32{1} << position;
        if ((memory.done & bit) != 0U) {
            continue; // finished on an earlier tick; counted below
        }
        const BtStatus status = tickChild(tick, node, position);
        if (status != BtStatus::Running) {
            memory.done |= bit;
            if (status == BtStatus::Success) {
                memory.succeeded |= bit;
            }
        }
    }
    for (u32 position = 0; position < node.childCount; ++position) {
        const u32 bit = u32{1} << position;
        if ((memory.done & bit) == 0U) {
            continue;
        }
        if ((memory.succeeded & bit) != 0U) {
            ++succeeded;
        } else {
            ++failed;
        }
    }
    BtStatus result = BtStatus::Running;
    if (allSucceed) {
        if (failed > 0) {
            result = BtStatus::Failure;
        } else if (succeeded == node.childCount) {
            result = BtStatus::Success;
        }
    } else {
        if (succeeded > 0) {
            result = BtStatus::Success;
        } else if (failed == node.childCount) {
            result = BtStatus::Failure;
        }
    }
    memory.running = result == BtStatus::Running;
    if (!memory.running) {
        memory.done = 0;
        memory.succeeded = 0;
    }
    return result;
}

BtStatus tickUtility(Tick& tick, const BtNode& node, BtNodeMemory& memory) {
    if (!memory.running) {
        f32 best = 0.0F;
        u32 chosen = node.childCount; // none
        for (u32 position = 0; position < node.childCount; ++position) {
            const f32 score = tick.def.scores()[node.firstScore + position](tick.context);
            if (score > best) {
                best = score;
                chosen = position;
            }
        }
        if (chosen == node.childCount) {
            return BtStatus::Failure; // nothing is worth doing
        }
        memory.child = chosen;
    }
    const BtStatus status = tickChild(tick, node, memory.child);
    memory.running = status == BtStatus::Running;
    return status;
}

BtStatus tickNode(Tick& tick, u32 index) {
    const BtNode& node = tick.def.nodes()[index];
    BtNodeMemory& memory = tick.memory[index];
    memory.stamp = tick.stamp;
    switch (node.type) {
        case BtNodeType::Sequence:
            return tickOrdered(tick, node, memory, BtStatus::Failure, false);
        case BtNodeType::Selector:
            return tickOrdered(tick, node, memory, BtStatus::Success, false);
        case BtNodeType::ReactiveSequence:
            return tickOrdered(tick, node, memory, BtStatus::Failure, true);
        case BtNodeType::ReactiveSelector:
            return tickOrdered(tick, node, memory, BtStatus::Success, true);
        case BtNodeType::Parallel:
            return tickParallel(tick, node, memory);
        case BtNodeType::Utility:
            return tickUtility(tick, node, memory);
        case BtNodeType::Inverter: {
            const BtStatus status = tickChild(tick, node, 0);
            if (status == BtStatus::Running) {
                return status;
            }
            return status == BtStatus::Success ? BtStatus::Failure : BtStatus::Success;
        }
        case BtNodeType::Repeater: {
            const BtStatus status = tickChild(tick, node, 0);
            memory.running = true;
            if (status == BtStatus::Failure) {
                memory.running = false;
                memory.value = 0.0F;
                return BtStatus::Failure;
            }
            if (status == BtStatus::Success) {
                memory.value += 1.0F;
                if (node.value > 0.0F && memory.value >= node.value) {
                    memory.running = false;
                    memory.value = 0.0F;
                    return BtStatus::Success;
                }
            }
            return BtStatus::Running; // again at the next tick
        }
        case BtNodeType::Cooldown: {
            if (!memory.running && tick.time < memory.readyAt) {
                return BtStatus::Failure; // cooling down
            }
            const BtStatus status = tickChild(tick, node, 0);
            if (status == BtStatus::Running) {
                memory.running = true;
                return status;
            }
            memory.running = false;
            memory.readyAt =
                tick.time + static_cast<f64>(node.value); // the cooldown starts when the child ends
            return status;
        }
        case BtNodeType::Wait: {
            if (!memory.running) {
                memory.running = true;
                memory.value = node.value;
            }
            memory.value -= tick.context.deltaSeconds;
            if (memory.value > 0.0F) {
                return BtStatus::Running;
            }
            memory.running = false;
            memory.value = 0.0F;
            return BtStatus::Success;
        }
        case BtNodeType::Condition:
            return node.condition(tick.context) ? BtStatus::Success : BtStatus::Failure;
        case BtNodeType::Action: {
            const BtStatus status = node.action(tick.context);
            memory.running = status == BtStatus::Running;
            return status;
        }
    }
    return BtStatus::Failure;
}

} // namespace

BtStatus tickBehaviorTree(ecs::SystemContext& context, ecs::Entity entity, BehaviorTree& tree,
                          f32 deltaSeconds) {
    const BehaviorTreeDef* def = tree.m_def.get();
    if (def == nullptr || def->nodeCount() == 0) {
        return BtStatus::Failure;
    }
    if (tree.m_memory.size() != def->nodeCount()) {
        tree.m_memory.assign(def->nodeCount(), BtNodeMemory{});
    }
    tree.m_time += static_cast<f64>(deltaSeconds);
    ++tree.m_tick;
    BtContext btContext{
        .system = context, .entity = entity, .blackboard = tree.m_blackboard, .deltaSeconds = deltaSeconds};
    Tick tick{.def = *def,
              .memory = tree.m_memory,
              .context = btContext,
              .time = tree.m_time,
              .stamp = tree.m_tick};
    tree.m_last = tickNode(tick, def->root());
    // A node this tick did not reach is dropped (a cooldown keeps its time): a branch that is no longer
    // chosen does not stay "running".
    for (BtNodeMemory& memory : tree.m_memory) {
        if (memory.stamp != tree.m_tick) {
            const f64 readyAt = memory.readyAt;
            memory = {};
            memory.readyAt = readyAt;
        }
    }
    return tree.m_last;
}

void behaviorTreeSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    for (auto [entity, tree] : context.view<BehaviorTree>()) {
        static_cast<void>(tickBehaviorTree(context, entity, tree, dt));
    }
}

void parallelBehaviorTreeSystem(ecs::SystemContext& context) {
    JobSystem* jobs = context.jobs();
    if (jobs == nullptr) {
        behaviorTreeSystem(context);
        return;
    }
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    const auto agents = context.view<BehaviorTree>();
    using Iterator = decltype(agents.begin());
    // A slice walks the view's positions [first, last): an iterator built at a position starts at the first
    // agent from there, so the slices cover every agent once.
    jobs->parallelFor(0, agents.leaderSize(), kBehaviorTreeGrain, [&](usize first, usize last) {
        for (Iterator agent(&agents, first), end(&agents, last); agent != end; ++agent) {
            auto [entity, tree] = *agent;
            static_cast<void>(tickBehaviorTree(context, entity, tree, dt));
        }
    });
}

} // namespace teserra::scene
