#include <teserra/scene/animator.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>

#include <algorithm>
#include <utility>

namespace teserra::scene {

u32 AnimatorDef::addState(std::string name, std::shared_ptr<const PropertyClip> clip, f32 speed) {
    TESERRA_ASSERT(find(name) == kAnyAnimatorState, "an animator has two states called the same");
    AnimatorState state;
    state.name = std::move(name);
    state.clip = std::move(clip);
    state.speed = speed;
    m_states.push_back(std::move(state));
    return static_cast<u32>(m_states.size() - 1);
}

void AnimatorDef::addTransition(u32 from, u32 to, std::vector<AnimatorCondition> conditions,
                                TransitionOptions options) {
    TESERRA_ASSERT(from == kAnyAnimatorState || from < m_states.size(),
                   "a transition leaves a state that does not exist");
    TESERRA_ASSERT(to < m_states.size(), "a transition leads to a state that does not exist");
    AnimatorTransition transition;
    transition.from = from;
    transition.to = to;
    transition.conditions = std::move(conditions);
    transition.options = options;
    m_transitions.push_back(std::move(transition));
}

u32 AnimatorDef::find(std::string_view name) const noexcept {
    for (usize index = 0; index < m_states.size(); ++index) {
        if (m_states[index].name == name) {
            return static_cast<u32>(index);
        }
    }
    return kAnyAnimatorState;
}

namespace {

// Whether every condition holds. A boolean parameter that a condition names with no value set counts as
// false.
bool holds(const Variables& parameters, const AnimatorTransition& transition) {
    return std::ranges::all_of(transition.conditions, [&](const AnimatorCondition& condition) {
        return compareVariable(parameters, condition.parameter, condition.op, condition.value);
    });
}

// The first transition that applies to the animator in `state`; null for none.
const AnimatorTransition* pick(const AnimatorDef& def, u32 state, const Variables& parameters, bool ended) {
    const auto ready = [&](const AnimatorTransition& transition) {
        return (!transition.options.waitForEnd || ended) && holds(parameters, transition);
    };
    for (const AnimatorTransition& transition : def.transitions()) {
        if (transition.from == state && ready(transition)) {
            return &transition;
        }
    }
    for (const AnimatorTransition& transition : def.transitions()) {
        if (transition.from == kAnyAnimatorState && transition.to != state && ready(transition)) {
            return &transition;
        }
    }
    return nullptr;
}

} // namespace

void animatorSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    for (auto [entity, animator, player] : context.view<Animator, AnimationPlayer>()) {
        const AnimatorDef* def = animator.def.get();
        if (def == nullptr || def->stateCount() == 0) {
            continue;
        }
        if (animator.state == kAnyAnimatorState) {
            animator.state = 0;
            player.clip = def->states()[0].clip;
            player.speed = def->states()[0].speed;
            player.play();
            context.sendEvent(AnimatorStateChanged{.entity = entity, .from = kAnyAnimatorState, .to = 0});
        }
        // A clip that does not loop has ended once the player stopped; one that loops never ends.
        const bool ended = !player.playing && player.clip != nullptr && !player.clip->loops();
        const AnimatorTransition* transition = pick(*def, animator.state, animator.parameters, ended);
        if (transition == nullptr) {
            continue;
        }
        for (const AnimatorCondition& condition : transition->conditions) {
            if (condition.consume) {
                animator.parameters.set(condition.parameter, false); // a trigger is used up
            }
        }
        const u32 from = animator.state;
        animator.state = transition->to;
        const AnimatorState& next = def->states()[transition->to];
        player.speed = next.speed;
        player.crossfadeTo(next.clip, transition->options.blendSeconds);
        context.sendEvent(AnimatorStateChanged{.entity = entity, .from = from, .to = transition->to});
    }
}

} // namespace teserra::scene
