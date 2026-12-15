#pragma once

// Behavior trees (docs/architecture/ecs.md#behavior-trees, #681): an agent that decides what to do from a
// tree of sequences, selectors, decorators and leaf functions, with a blackboard for what it knows. Like the
// state machines, the tree is shared data (BehaviorTreeDef, built once) and the callbacks are plain
// functions, so an agent is a small component (BehaviorTree) that ends with its entity and holds nothing that
// can dangle.
//
//   enum Key : u32 { kTarget, kHome };
//   BehaviorTreeBuilder b;
//   const u32 root = b.selector({
//       b.sequence({b.condition(playerNear), b.action(chase)}),    // chase the player if near ...
//       b.action(patrol)});                                        // ... otherwise patrol
//   auto def = std::make_shared<BehaviorTreeDef>(b.build(root));
//
//   level.add<BehaviorTree>(guard, BehaviorTree{def});
//   level.systems()
//       .add(ecs::Phase::Update, "guard_ai", behaviorTreeSystem)
//       .writes<BehaviorTree>().writes<Transform>().readsResource<Time>();
//
// With many agents whose tasks change only their own entity, parallelBehaviorTreeSystem() ticks them on the
// job system instead.
//
// Every frame the tree is ticked from the root. A leaf returns Success, Failure or Running. A sequence or
// selector remembers the child it is on while that runs and resumes there (so `sequence({wait(2), shoot})`
// waits two seconds once); the reactive ones start from the first child every tick, so their conditions are
// tested again and a chase stops the moment the player is out of reach. A repeater remembers its count, a
// cooldown and a wait their time. A running branch that is no longer chosen is dropped without a call.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// How a node of a behavior tree ended its tick.
enum class BtStatus : u8 {
    Success,
    Failure,
    Running
};

/// What an agent knows, by the game's own numbers (an enum is fine): a few typed values. A key holds one type
/// at a time, and setting it again replaces the value.
class Blackboard {
public:
    using Value = std::variant<bool, i32, f32, Vec2, ecs::Entity>;
    static constexpr usize kMaxEntries = 16;

    /// Sets `key` to `value`, or replaces what it held. Returns false, changing nothing, when kMaxEntries
    /// other keys are in use.
    template <typename T>
    bool set(u32 key, T value) noexcept {
        return setValue(key, Value{value});
    }
    /// The value of `key` if it is set and holds a T.
    template <typename T>
    [[nodiscard]] std::optional<T> get(u32 key) const noexcept {
        const Value* found = find(key);
        const T* held = found != nullptr ? std::get_if<T>(found) : nullptr;
        if (held == nullptr) {
            return std::nullopt;
        }
        return *held;
    }
    /// The value of `key`, or `fallback` for a key that is not set or holds another type.
    template <typename T>
    [[nodiscard]] T getOr(u32 key, T fallback) const noexcept {
        return get<T>(key).value_or(fallback);
    }
    [[nodiscard]] bool has(u32 key) const noexcept { return find(key) != nullptr; }
    void erase(u32 key) noexcept;
    void clear() noexcept { m_count = 0; }
    [[nodiscard]] usize size() const noexcept { return m_count; }

    /// One key and its value.
    struct Entry {
        /// The key, as the game numbered it.
        u32 key = 0;
        /// What the key holds.
        Value value;
    };
    /// What is set, in the order the keys were first set (for a debug view).
    [[nodiscard]] std::span<const Entry> entries() const noexcept { return {m_entries.data(), m_count}; }

private:
    [[nodiscard]] const Value* find(u32 key) const noexcept;
    bool setValue(u32 key, Value value) noexcept;

    std::array<Entry, kMaxEntries> m_entries{};
    usize m_count = 0;
};

class BehaviorTree;

/// What a leaf, a condition or a score sees: the system's access to the world, the entity, its blackboard
/// and the frame's game-time delta.
struct BtContext {
    ecs::SystemContext& system;
    ecs::Entity entity;
    Blackboard& blackboard;
    f32 deltaSeconds = 0.0F;
};

/// A task: does a bit of work and says how it went. Plain function; no captures.
using BtAction = BtStatus (*)(BtContext& context);
/// A yes or no on what the agent knows or sees.
using BtCondition = bool (*)(const BtContext& context);
/// How good an action is right now, for a utility selector: higher wins, 0 or less is not chosen.
using BtScore = f32 (*)(const BtContext& context);

/// The kinds of node.
enum class BtNodeType : u8 {
    Sequence,         ///< runs its children in order; fails at the first failure, succeeds after the last
    Selector,         ///< runs its children in order; succeeds at the first success, fails after the last
    ReactiveSequence, ///< a Sequence that starts from its first child every tick
    ReactiveSelector, ///< a Selector that starts from its first child every tick
    Wait,             ///< Running for `seconds`, then Success
    Parallel,         ///< ticks all its children every tick; see BtParallelPolicy
    Utility,          ///< ticks the child with the best score, and keeps it while it runs
    Inverter,         ///< Success becomes Failure and the other way; Running stays
    Repeater, ///< runs its child again `count` times (0: for ever) while it succeeds; fails if the child does
    Cooldown, ///< lets its child run, then fails for `seconds` instead of running it again
    Condition, ///< Success if the condition holds, else Failure
    Action,    ///< calls the task
};

/// When a parallel node is done.
enum class BtParallelPolicy : u8 {
    AllSucceed, ///< Success when every child succeeded, Failure as soon as one fails
    AnySucceeds ///< Success as soon as one child succeeds, Failure when every child failed
};

/// One node of a tree: its type, its children as indices into the definition, and what the type needs.
struct BtNode {
    BtNodeType type = BtNodeType::Sequence;
    BtParallelPolicy policy = BtParallelPolicy::AllSucceed;
    /// The first child and the number of children, in BehaviorTreeDef::children().
    u32 firstChild = 0;
    u32 childCount = 0;
    /// Repeater: how many times (0 for ever). Cooldown and Wait: seconds.
    f32 value = 0.0F;
    BtAction action = nullptr;
    BtCondition condition = nullptr;
    /// A Utility node's children are scored by these, one per child, in BehaviorTreeDef::scores().
    u32 firstScore = 0;
};

/// A finished tree: nodes and the children lists, shared by the agents that run it.
class BehaviorTreeDef {
public:
    [[nodiscard]] usize nodeCount() const noexcept { return m_nodes.size(); }
    [[nodiscard]] const std::vector<BtNode>& nodes() const noexcept { return m_nodes; }
    [[nodiscard]] const std::vector<u32>& children() const noexcept { return m_children; }
    [[nodiscard]] const std::vector<BtScore>& scores() const noexcept { return m_scores; }
    /// The node to tick first.
    [[nodiscard]] u32 root() const noexcept { return m_root; }
    /// The name of a node (#686): the name a leaf was given when it was built or read from a file, for a
    /// debug view; empty for a node without one and for an index that is not a node.
    [[nodiscard]] std::string_view name(u32 node) const noexcept {
        return node < m_names.size() ? std::string_view(m_names[node]) : std::string_view{};
    }

private:
    friend class BehaviorTreeBuilder;
    std::vector<BtNode> m_nodes;
    std::vector<std::string> m_names;
    std::vector<u32> m_children;
    std::vector<BtScore> m_scores;
    u32 m_root = 0;
};

/// Builds a BehaviorTreeDef from the leaves up: every function returns the index of the node it made, which a
/// parent takes as a child.
class BehaviorTreeBuilder {
public:
    u32 sequence(std::initializer_list<u32> children);
    u32 selector(std::initializer_list<u32> children);
    u32 reactiveSequence(std::initializer_list<u32> children);
    u32 reactiveSelector(std::initializer_list<u32> children);
    /// Running for `seconds` of game time, then Success.
    u32 wait(f32 seconds);
    u32 parallel(std::initializer_list<u32> children, BtParallelPolicy policy = BtParallelPolicy::AllSucceed);
    /// A scored choice: each child is an action node with the function that scores it, best score first.
    struct Scored {
        BtScore score = nullptr;
        u32 node = 0;
    };
    u32 utility(std::initializer_list<Scored> choices);
    /// The same from a list that is not known at compile time (a tree read from a file): `type` is Sequence,
    /// Selector, ReactiveSequence, ReactiveSelector or Parallel (with `policy`).
    u32 composite(BtNodeType type, std::span<const u32> children,
                  BtParallelPolicy policy = BtParallelPolicy::AllSucceed);
    u32 utility(std::span<const Scored> choices);
    u32 inverter(u32 child);
    /// `count` times, or for ever for 0.
    u32 repeater(u32 child, u32 count = 0);
    u32 cooldown(u32 child, f32 seconds);
    /// A yes or no. The optional `name` is only for debug views (BehaviorTreeDef::name()); a tree file gives
    /// its leaves their names.
    u32 condition(BtCondition test, std::string name = {});
    /// A task, with an optional `name` like a condition's.
    u32 action(BtAction task, std::string name = {});

    /// The tree with `root` as its root. The builder can go on to make another.
    [[nodiscard]] BehaviorTreeDef build(u32 root) const;

private:
    u32 decorator(BtNodeType type, u32 child, f32 value);
    u32 add(const BtNode& node, std::string name = {});

    std::vector<BtNode> m_nodes;
    std::vector<std::string> m_names;
    std::vector<u32> m_children;
    std::vector<BtScore> m_scores;
};

/// What a node remembers between ticks while it runs.
struct BtNodeMemory {
    /// The child a sequence, selector or utility node is on.
    u32 child = 0;
    /// A repeater's runs so far, a wait's seconds left.
    f32 value = 0.0F;
    /// Parallel: a bit per child, set when that child has finished, and one more in `succeeded` when it
    /// succeeded (up to 32 children).
    u32 done = 0;
    u32 succeeded = 0;
    /// The tick that last reached the node: a node that a tick does not reach is dropped, so a branch that is
    /// no longer chosen does not stay "running".
    u32 stamp = 0;
    /// Whether the node was running at the end of the last tick.
    bool running = false;
    /// A cooldown: the agent's time (BehaviorTree::time()) at which its child may run again.
    f64 readyAt = 0.0;
};

/// The agent of an entity: its tree, what it knows, and where each running node is.
class BehaviorTree {
public:
    BehaviorTree() = default;
    explicit BehaviorTree(std::shared_ptr<const BehaviorTreeDef> def)
        : m_def(std::move(def)) {}

    [[nodiscard]] const std::shared_ptr<const BehaviorTreeDef>& definition() const noexcept { return m_def; }
    [[nodiscard]] Blackboard& blackboard() noexcept { return m_blackboard; }
    [[nodiscard]] const Blackboard& blackboard() const noexcept { return m_blackboard; }
    /// Game time the agent has ticked for, in seconds: what a cooldown counts against, so it goes on while
    /// its branch is not the one being run.
    [[nodiscard]] f64 time() const noexcept { return m_time; }
    /// How the last tick of the whole tree ended.
    [[nodiscard]] BtStatus lastStatus() const noexcept { return m_last; }
    /// The nodes that were running at the end of the last tick, for a debug view: a node's index in the
    /// definition.
    [[nodiscard]] std::vector<u32> runningNodes() const;
    /// Forgets where every node was: the next tick starts from the root.
    void reset() noexcept;

private:
    friend BtStatus tickBehaviorTree(ecs::SystemContext& context, ecs::Entity entity, BehaviorTree& tree,
                                     f32 deltaSeconds);

    std::shared_ptr<const BehaviorTreeDef> m_def;
    Blackboard m_blackboard;
    std::vector<BtNodeMemory> m_memory;
    BtStatus m_last = BtStatus::Failure;
    f64 m_time = 0.0;
    u32 m_tick = 0;
};

inline constexpr std::string_view kBehaviorTreeSystemName = "teserra.behavior_trees";

/// Ticks the tree of every BehaviorTree once. Not registered by Scene: a game adds it with the access its
/// tasks use (see the top of this file).
void behaviorTreeSystem(ecs::SystemContext& context);

/// How many agents a slice of parallelBehaviorTreeSystem() ticks.
inline constexpr usize kBehaviorTreeGrain = 64;

/// Ticks the tree of every BehaviorTree once, like behaviorTreeSystem(), with the agents split in slices of
/// kBehaviorTreeGrain over the schedule's job system (SystemContext::jobs()); without one it is
/// behaviorTreeSystem(). The tasks of several agents run at the same time, so it is for trees whose tasks
/// change only their own entity (its components and blackboard) and read only what no task of the system
/// changes: no commands(), no events, no shared counters. Such a tree ends every frame as it would on one
/// thread.
void parallelBehaviorTreeSystem(ecs::SystemContext& context);

/// Ticks one tree of an agent now, outside the system (a test, or an agent that thinks on its own schedule),
/// and returns how it ended.
BtStatus tickBehaviorTree(ecs::SystemContext& context, ecs::Entity entity, BehaviorTree& tree,
                          f32 deltaSeconds);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::BehaviorTree, "BehaviorTree");
