#include <teserra/scene/animator.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/animator_file.hpp>
#include <teserra/scene/skeleton.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace teserra::scene {

u32 AnimatorDef::addState(std::string name, std::shared_ptr<const PropertyClip> clip, f32 speed) {
    return addState(std::move(name), std::move(clip), nullptr, speed);
}

u32 AnimatorDef::addState(std::string name, std::shared_ptr<const SkeletalClip> skeletalClip, f32 speed) {
    return addState(std::move(name), nullptr, std::move(skeletalClip), speed);
}

u32 AnimatorDef::addState(std::string name, std::nullptr_t /*noClip*/, f32 speed) {
    return addState(std::move(name), nullptr, nullptr, speed);
}

u32 AnimatorDef::addState(std::string name, std::shared_ptr<const PropertyClip> clip,
                          std::shared_ptr<const SkeletalClip> skeletalClip, f32 speed) {
    TESERRA_ASSERT(find(name) == kAnyAnimatorState, "an animator has two states called the same");
    AnimatorState state;
    state.name = std::move(name);
    state.clip = std::move(clip);
    state.skeletalClip = std::move(skeletalClip);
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

namespace {

// Starts `clip` on `player` (fading in over `blendSeconds`, or at once), or stops the player when the state
// has no clip of its kind: what it showed last stays. Nothing for an entity without such a player.
template <typename Player, typename Clip>
void start(Player* player, const std::shared_ptr<const Clip>& clip, f32 speed, f32 blendSeconds) {
    if (player == nullptr) {
        return;
    }
    if (clip == nullptr) {
        player->clip = nullptr;
        player->blendFrom = nullptr;
        return;
    }
    player->speed = speed;
    player->crossfadeTo(clip, blendSeconds);
}

// Whether a player plays a clip, and whether that clip ended: a clip that does not loop has ended once the
// player stopped; one that loops never ends.
template <typename Player>
bool plays(const Player* player) noexcept {
    return player != nullptr && player->clip != nullptr;
}
template <typename Player>
bool endedOrIdle(const Player* player) noexcept {
    return !plays(player) || (!player->playing && !player->clip->loops());
}

} // namespace

namespace {

// Takes the definition from the animator's file if it loaded or changed since the last time, and keeps the
// one that plays if the file does not read. True when the animator went on into a state of the new
// definition (so that its clips start again).
bool refreshFromSource(Animator& animator, const AnimatorContext& tables) {
    if (!animator.source.isReady() ||
        (animator.sourceRead && animator.source.version() == animator.sourceVersion)) {
        return false;
    }
    static const AnimatorClips kNoClips;
    static const SkeletalClips kNoSkeletalClips;
    animator.sourceRead = true;
    animator.sourceVersion = animator.source.version();
    Result<AnimatorDef> read =
        parseAnimatorDef(animator.source.get().json, tables.clips != nullptr ? *tables.clips : kNoClips,
                         tables.skeletalClips != nullptr ? *tables.skeletalClips : kNoSkeletalClips);
    if (!read) {
        TESERRA_LOG_WARN(LogCategory::Scene, "An animator file was not used: {}", read.error().message);
        return false;
    }
    const std::string current(animator.stateName());
    animator.def = std::make_shared<const AnimatorDef>(std::move(*read));
    animator.state = current.empty() ? kAnyAnimatorState : animator.def->find(current);
    return animator.state != kAnyAnimatorState;
}

// The state an animator enters first: the one it resumes in when the definition has it, else the first.
u32 firstState(const AnimatorDef& def, Animator& animator) {
    if (animator.resumeState.empty()) {
        return 0;
    }
    const u32 found = def.find(animator.resumeState);
    if (found == kAnyAnimatorState) {
        TESERRA_LOG_WARN(LogCategory::Scene, "An animator was to resume in '{}', which it has no state for",
                         animator.resumeState);
    }
    animator.resumeState.clear();
    return found == kAnyAnimatorState ? 0 : found;
}

} // namespace

void animatorSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const AnimatorContext& tables = context.resource<const AnimatorContext>();
    for (auto [entity, animator] : context.view<Animator>()) {
        const bool restart = refreshFromSource(animator, tables);
        const AnimatorDef* def = animator.def.get();
        AnimationPlayer* properties = context.tryGet<AnimationPlayer>(entity);
        SkeletalPlayer* skeletal = context.tryGet<SkeletalPlayer>(entity);
        if (def == nullptr || def->stateCount() == 0 || (properties == nullptr && skeletal == nullptr)) {
            continue;
        }
        if (restart) {
            // The state is still there, in the new definition: its clips may have changed.
            const AnimatorState& state = def->states()[animator.state];
            start(properties, state.clip, state.speed, 0.0F);
            start(skeletal, state.skeletalClip, state.speed, 0.0F);
        }
        if (animator.state == kAnyAnimatorState) {
            animator.state = firstState(*def, animator);
            const AnimatorState& first = def->states()[animator.state];
            start(properties, first.clip, first.speed, 0.0F);
            start(skeletal, first.skeletalClip, first.speed, 0.0F);
            context.sendEvent(
                AnimatorStateChanged{.entity = entity, .from = kAnyAnimatorState, .to = animator.state});
        }
        // A state has ended once each of its clips has; a state whose clips play on no player never ends.
        const bool ended =
            (plays(properties) || plays(skeletal)) && endedOrIdle(properties) && endedOrIdle(skeletal);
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
        start(properties, next.clip, next.speed, transition->options.blendSeconds);
        start(skeletal, next.skeletalClip, next.speed, transition->options.blendSeconds);
        context.sendEvent(AnimatorStateChanged{.entity = entity, .from = from, .to = transition->to});
    }
}

} // namespace teserra::scene
