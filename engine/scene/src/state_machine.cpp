#include <teserra/scene/state_machine.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>

#include <memory>
#include <string>
#include <utility>

namespace teserra::scene {

u32 StateMachineDef::addState(std::string name, StateActions actions) {
    TESERRA_ASSERT(find(name) == kAnyState, "a state machine has two states called the same");
    m_states.push_back({.name = std::move(name), .actions = actions});
    return static_cast<u32>(m_states.size() - 1);
}

void StateMachineDef::addTransition(u32 from, u32 to, StateCondition when) {
    TESERRA_ASSERT(from == kAnyState || from < m_states.size(),
                   "a transition leaves a state that does not exist");
    TESERRA_ASSERT(to < m_states.size(), "a transition leads to a state that does not exist");
    TESERRA_ASSERT(when != nullptr, "a transition needs a condition");
    m_transitions.push_back({.from = from, .to = to, .when = when});
}

u32 StateMachineDef::find(std::string_view name) const noexcept {
    for (usize index = 0; index < m_states.size(); ++index) {
        if (m_states[index].name == name) {
            return static_cast<u32>(index);
        }
    }
    return kAnyState;
}

std::string_view StateMachineDef::name(u32 state) const noexcept {
    return state < m_states.size() ? std::string_view(m_states[state].name) : std::string_view{};
}

namespace {

// The target of the first transition of `state` whose condition holds, then of the any-state ones; kAnyState
// for none.
u32 firstTransition(const StateMachineDef& def, u32 state, const StateContext& context) {
    for (const StateMachineDef::Transition& transition : def.transitions()) {
        if (transition.from == state && transition.when(context)) {
            return transition.to;
        }
    }
    for (const StateMachineDef::Transition& transition : def.transitions()) {
        // An any-state transition to the state the machine is in does nothing: "after an alarm go to idle"
        // does not restart idle every frame.
        if (transition.from == kAnyState && transition.to != state && transition.when(context)) {
            return transition.to;
        }
    }
    return kAnyState;
}

} // namespace

void StateMachine::setDefinition(std::shared_ptr<const StateMachineDef> def) {
    const std::string current(stateName());
    m_def = std::move(def);
    const u32 kept = current.empty() || m_def == nullptr ? kAnyState : m_def->find(current);
    m_state = kept;
    m_next = kept == kAnyState ? 0 : kAnyState;
    if (kept == kAnyState) {
        m_time = 0.0F;
    }
    if (!m_pending.empty() && m_def != nullptr) {
        const std::string pending = std::move(m_pending);
        m_pending.clear();
        resumeIn(pending);
    }
}

void StateMachine::resumeIn(std::string_view name) {
    if (m_def == nullptr) {
        m_pending = std::string(name);
        return;
    }
    const u32 state = m_def->find(name);
    if (state == kAnyState) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "A state machine was asked to resume in '{}', which it has no state for", name);
        return;
    }
    m_next = state;
}

void stateMachineSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    for (auto [entity, machine] : context.view<StateMachine>()) {
        const std::shared_ptr<const StateMachineDef> def =
            machine.m_def; // a callback cannot swap it under us
        if (def == nullptr || def->stateCount() == 0) {
            continue;
        }
        StateContext state{.system = context, .entity = entity, .machine = machine, .deltaSeconds = dt};
        for (u32 changes = 0; changes < kMaxStateChangesPerFrame; ++changes) {
            u32 target = kAnyState;
            if (machine.m_next != kAnyState) {
                target = machine.m_next;
                machine.m_next = kAnyState;
                if (target >= def->stateCount()) {
                    TESERRA_LOG_WARN(LogCategory::Scene, "A state machine was asked to enter state {} of {}",
                                     target, def->stateCount());
                    target = kAnyState;
                }
            } else if (machine.m_state != kAnyState) {
                target = firstTransition(*def, machine.m_state, state);
            }
            if (target == kAnyState) {
                break;
            }
            const u32 from = machine.m_state;
            if (from != kAnyState && def->states()[from].actions.onExit != nullptr) {
                def->states()[from].actions.onExit(state);
            }
            machine.m_state = target;
            machine.m_time = 0.0F;
            if (def->states()[target].actions.onEnter != nullptr) {
                def->states()[target].actions.onEnter(state);
            }
            context.sendEvent(StateChanged{.entity = entity, .from = from, .to = target});
        }
        if (machine.m_state != kAnyState && machine.m_state < def->stateCount()) {
            if (const StateAction update = def->states()[machine.m_state].actions.onUpdate) {
                update(state);
            }
            machine.m_time += dt;
        }
    }
}

} // namespace teserra::scene
