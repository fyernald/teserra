#pragma once

// Finite state machines from data and plain functions (docs/architecture/ecs.md#state-machines, #680): an
// enemy that idles, chases and attacks, a door that opens and closes. The states and the transitions between
// them are a shared StateMachineDef; an entity has a small StateMachine component that points at it and knows
// the state it is in, so the machine ends with its entity and holds no call that could dangle.
//
//   enum Enemy : u32 { Idle, Chase, Attack };
//   auto def = std::make_shared<StateMachineDef>();
//   def->addState("Idle", {.onUpdate = look});
//   def->addState("Chase", {.onEnter = startRun, .onUpdate = follow});
//   def->addState("Attack", {.onEnter = swing});
//   def->addTransition(Idle, Chase, playerNear);
//   def->addTransition(Chase, Attack, playerInReach);
//   def->addTransition(kAnyState, Idle, playerGone);
//
//   level.add<StateMachine>(enemy, StateMachine{.def = def});
//   level.systems()
//       .add(ecs::Phase::Update, "enemy_ai", stateMachineSystem)
//       .writes<StateMachine>().writes<Transform>().readsResource<Time>().sendsEvents<StateChanged>();
//
// The callbacks are functions of a StateContext (no captures: what they need is in the context and in the
// components the system declares). The game registers the system with the access its callbacks use, as for
// any system.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

class StateMachine;

/// A state that is not one: the `from` of a transition that leaves every state.
inline constexpr u32 kAnyState = 0xFFFFFFFFU;

/// What a callback of a state machine sees: the system's access to the world, the entity, and the machine.
struct StateContext {
    /// The system that runs the machines, for reading and writing the world.
    ecs::SystemContext& system;
    /// The entity of the machine.
    ecs::Entity entity;
    /// The machine, to ask for a change of state with request().
    StateMachine& machine;
    /// Game time of this frame, in seconds.
    f32 deltaSeconds = 0.0F;
};

/// What a state does on entering, every frame it is in, and on leaving. Plain functions; nullptr does
/// nothing.
using StateAction = void (*)(StateContext& context);
/// Whether a transition applies. A transition is tested in the order it was added.
using StateCondition = bool (*)(const StateContext& context);

/// The callbacks of a state; see StateAction.
struct StateActions {
    /// Called once when the state is entered.
    StateAction onEnter = nullptr;
    /// Called every frame the machine is in the state.
    StateAction onUpdate = nullptr;
    /// Called once when the state is left.
    StateAction onExit = nullptr;
};

/// The states and transitions of one kind of machine, built once and shared by the entities that have it.
class StateMachineDef {
public:
    /// Adds a state and returns its id, which is its index: the first state added is 0, the one a machine
    /// starts in.
    u32 addState(std::string name, StateActions actions = {});
    /// A transition from `from` (or kAnyState) to `to`, taken when `when` is true. The transitions of the
    /// current state are tested in the order they were added, then those from kAnyState (which are skipped
    /// when they lead to the state the machine is already in); the first that is true is taken. A transition
    /// from a state to itself is taken and starts the state over. Asserts that the states exist.
    void addTransition(u32 from, u32 to, StateCondition when);

    /// How many states there are.
    [[nodiscard]] usize stateCount() const noexcept { return m_states.size(); }
    /// The id of the state called `name`, or kAnyState if there is none.
    [[nodiscard]] u32 find(std::string_view name) const noexcept;
    /// The name of a state, or empty for an id that is none.
    [[nodiscard]] std::string_view name(u32 state) const noexcept;

    /// A state of the machine.
    struct State {
        /// What the state is called, as StateMachineDef::find() gives it.
        std::string name;
        /// What the state does.
        StateActions actions;
    };
    /// A change of state, taken when its condition is true.
    struct Transition {
        /// The state it leaves, or kAnyState for every state.
        u32 from = kAnyState;
        /// The state it enters.
        u32 to = 0;
        /// Whether it applies.
        StateCondition when = nullptr;
    };
    /// The states, indexed by their ids.
    [[nodiscard]] const std::vector<State>& states() const noexcept { return m_states; }
    /// The transitions, in the order they were added.
    [[nodiscard]] const std::vector<Transition>& transitions() const noexcept { return m_transitions; }

private:
    std::vector<State> m_states;
    std::vector<Transition> m_transitions;
};

/// The machine of an entity: its definition and where it is.
class StateMachine {
public:
    StateMachine() = default;
    /// A machine that runs `def` and starts in the state `initial`.
    explicit StateMachine(std::shared_ptr<const StateMachineDef> def, u32 initial = 0) noexcept
        : m_def(std::move(def)), m_next(initial) {}

    /// The definition the machine runs.
    [[nodiscard]] const std::shared_ptr<const StateMachineDef>& definition() const noexcept { return m_def; }
    /// The current state, or kAnyState before the system first ran it.
    [[nodiscard]] u32 state() const noexcept { return m_state; }
    /// The name of the current state, for a debug view.
    [[nodiscard]] std::string_view stateName() const noexcept {
        return m_def != nullptr ? m_def->name(m_state) : std::string_view{};
    }
    /// Seconds spent in the current state (game time), 0 on the frame it was entered.
    [[nodiscard]] f32 timeInState() const noexcept { return m_time; }
    /// Asks for `state` to be entered at the next evaluation of the transitions, before the conditions are
    /// tested: for a callback or a game system that knows better than a condition. Entering the state it is
    /// in starts it over. An id that is no state is ignored with a warning.
    void request(u32 state) noexcept { m_next = state; }
    /// Whether a state change is waiting.
    [[nodiscard]] bool hasRequest() const noexcept { return m_next != kAnyState; }

    /// Runs `def` from now on, for a definition read again from its file. A machine in a state that `def`
    /// has a state of the same name for goes on in it, with its time and without calling a callback; any
    /// other machine enters the first state at the next run, without the old state's onExit (its functions
    /// may be gone), or the state a resumeIn() waits for. A request made for the old definition is dropped.
    void setDefinition(std::shared_ptr<const StateMachineDef> def);
    /// Enters the state called `name` at the next run, through its onEnter and with its time from 0, instead
    /// of the state it would enter: what a scene file restores. A machine with no definition yet keeps the
    /// name until setDefinition() gives it one; a name the definition has no state for is ignored with a
    /// warning.
    void resumeIn(std::string_view name);
    /// The state resumeIn() named that waits for a definition; empty for none.
    [[nodiscard]] const std::string& pendingState() const noexcept { return m_pending; }

private:
    friend void stateMachineSystem(ecs::SystemContext& context);

    std::shared_ptr<const StateMachineDef> m_def;
    u32 m_state = kAnyState; // not entered yet
    u32 m_next = 0;          // the first evaluation enters this one
    f32 m_time = 0.0F;
    std::string m_pending; // a state to resume in once there is a definition
};

/// Sent when a machine moves from one state to another (and, with `from` = kAnyState, when it is first
/// entered).
struct StateChanged {
    /// The entity of the machine.
    ecs::Entity entity{};
    /// The state it left, or kAnyState when it was first entered.
    u32 from = kAnyState;
    /// The state it entered.
    u32 to = 0;
};

/// The name the state machine system is registered under, to order a game's systems around it.
inline constexpr std::string_view kStateMachineSystemName = "teserra.state_machines";

/// Runs every StateMachine: enters a state that was requested or the first one, takes the first true
/// transition (at most kMaxStateChangesPerFrame in a row, so two states that lead to each other do not spin),
/// then calls the update of the state it ends in and adds the frame to the time in it. Not registered by
/// Scene: a game adds it with the access its callbacks use (see the top of this file).
void stateMachineSystem(ecs::SystemContext& context);

/// How many state changes one machine makes in one frame at most.
inline constexpr u32 kMaxStateChangesPerFrame = 8;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::StateMachine, "StateMachine");
