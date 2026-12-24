#pragma once

// Animation state machines (docs/architecture/ecs.md#animator, #697, part of #589): a character that idles,
// runs and attacks, switching between clips by parameters the game sets, with a blend between them. The
// states and the transitions are an AnimatorDef shared by the characters that have it; an entity has an
// Animator with the parameters and an AnimationPlayer that plays what the Animator picks.
//
//   auto def = std::make_shared<AnimatorDef>();
//   const u32 idle = def->addState("idle", idleClip);
//   const u32 run = def->addState("run", runClip);
//   const u32 attack = def->addState("attack", attackClip);
//   def->addTransition(idle, run, {{"speed", CompareOp::Greater, 0.1F}}, {.blendSeconds = 0.15F});
//   def->addTransition(run, idle, {{"speed", CompareOp::AtMost, 0.1F}}, {.blendSeconds = 0.15F});
//   def->addTransition(kAnyAnimatorState, attack, {{"attack", CompareOp::Equal, true, /*consume=*/true}});
//   def->addTransition(attack, idle, {}, {.waitForEnd = true, .blendSeconds = 0.1F});
//
//   level.add<AnimationPlayer>(hero);
//   level.add<Animator>(hero, Animator{def});
//   level.world().get<Animator>(hero).parameters.set("speed", 3.0F);      // from the game's own systems
//   level.world().get<Animator>(hero).parameters.set("attack", true);     // a trigger: used up by its
//   transition
//
// A state can play a skeletal clip instead of a property clip, or both at once (a run that bends the legs and
// moves the shadow): the Animator starts the skeletal clip on the entity's SkeletalPlayer, with the same
// crossfade, and a state that waits for the end waits for both of its clips.
//
//   const u32 walk = def->addState("walk", std::make_shared<SkeletalClip>(*walkClip));
//   level.add<SkeletalPlayer>(hero);
//
// The players' events (clip events such as the moment a blow lands) go off as in any clip. Needs the assets
// module (the clips are property clips and glTF animations).
//
// An Animator can take its definition from an animator file (`.tanimator`, animator_file.hpp) that reloads
// while the game runs:
//
//   const auto file = app.assets().load<AnimatorFile>("assets://hero.tanimator");
//   level.add<Animator>(hero, Animator{.source = file});

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/variables.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

class SkeletalClip;

/// The text of an animator file as an asset (`*.tanimator`), so that the registry reloads it when the file
/// changes and `version()` tells that it did. An Animator with a `source` takes the definition that
/// parseAnimatorDef() reads from it (see AnimatorFileLoader).
struct AnimatorFile {
    /// The text of the file, JSON.
    std::string json;
};

/// The `from` of a transition that leaves every state.
inline constexpr u32 kAnyAnimatorState = 0xFFFFFFFFU;

/// A test of a parameter: it compares with `op` to `value` (a boolean, an integer, a float or a string; see
/// compareVariable()), and a `consume` condition resets a boolean parameter (a trigger) to false when its
/// transition is taken.
struct AnimatorCondition {
    /// The parameter to test.
    std::string parameter;
    /// How the parameter is compared with `value`.
    CompareOp op = CompareOp::Equal;
    /// The value to compare with.
    Variables::Value value{true};
    /// Whether taking the transition resets the boolean parameter to false.
    bool consume = false;
};

/// How a transition behaves once its conditions hold.
struct TransitionOptions {
    /// Seconds to fade from the clip that plays into the next; 0 switches at once.
    f32 blendSeconds = 0.0F;
    /// Only after the clip that plays ended: for a clip that does not loop (an attack that returns to idle),
    /// and never for one that loops.
    bool waitForEnd = false;
};

/// A state of an animator: the clips it plays, each on its own player of the entity. A state has at least
/// one.
struct AnimatorState {
    /// What the state is called, as AnimatorDef::find() and Animator::stateName() give it.
    std::string name;
    /// Played on the entity's AnimationPlayer; null for none.
    std::shared_ptr<const PropertyClip> clip;
    /// Played on the entity's SkeletalPlayer; null for none.
    std::shared_ptr<const SkeletalClip> skeletalClip;
    /// Multiplies the player's speed in this state.
    f32 speed = 1.0F;
};

/// A change of state of an animator, taken when its conditions hold.
struct AnimatorTransition {
    /// The state it leaves, or kAnyAnimatorState for every state.
    u32 from = kAnyAnimatorState;
    /// The state it enters.
    u32 to = 0;
    /// All of them must hold; none always holds.
    std::vector<AnimatorCondition> conditions;
    /// How the change of state looks and when it may happen.
    TransitionOptions options;
};

/// The states and transitions of one kind of character.
class AnimatorDef {
public:
    /// Adds a state that plays `clip` and returns its id, which is its index: the first is the one an
    /// animator starts in.
    u32 addState(std::string name, std::shared_ptr<const PropertyClip> clip, f32 speed = 1.0F);
    /// Adds a state that plays a skeletal clip.
    u32 addState(std::string name, std::shared_ptr<const SkeletalClip> skeletalClip, f32 speed = 1.0F);
    /// Adds a state that plays no clip (a state the game drives itself): `addState("idle", nullptr)`.
    u32 addState(std::string name, std::nullptr_t noClip, f32 speed = 1.0F);
    /// Adds a state that plays a property clip and a skeletal clip together, at the same speed; either may
    /// be null.
    u32 addState(std::string name, std::shared_ptr<const PropertyClip> clip,
                 std::shared_ptr<const SkeletalClip> skeletalClip, f32 speed = 1.0F);
    /// A transition from `from` (or kAnyAnimatorState) to `to`, in priority order: the transitions of the
    /// current state are tested in the order added, then the any-state ones (skipped when they lead to the
    /// state the animator is in). Asserts that the states exist.
    void addTransition(u32 from, u32 to, std::vector<AnimatorCondition> conditions = {},
                       TransitionOptions options = {});

    /// How many states there are.
    [[nodiscard]] usize stateCount() const noexcept { return m_states.size(); }
    /// The states, indexed by their ids.
    [[nodiscard]] const std::vector<AnimatorState>& states() const noexcept { return m_states; }
    /// The transitions, in the order they were added.
    [[nodiscard]] const std::vector<AnimatorTransition>& transitions() const noexcept {
        return m_transitions;
    }
    /// The id of the state called `name`, or kAnyAnimatorState.
    [[nodiscard]] u32 find(std::string_view name) const noexcept;

private:
    std::vector<AnimatorState> m_states;
    std::vector<AnimatorTransition> m_transitions;
};

/// The animator of an entity: its definition, its parameters and its state.
struct Animator { // NOLINT(bugprone-exception-escape): the implicit move of the parameters may allocate
    /// The states and transitions; null until set, or until `source` is read.
    std::shared_ptr<const AnimatorDef> def{};
    /// An animator file to take `def` from: the system reads it with the AnimatorContext's clips when it is
    /// ready, and again when the file changes (hot reload). The animator stays in the state it is in when
    /// the new definition has a state of that name, and starts that state's clips again; otherwise it
    /// enters the first state. A file that does not read is logged and leaves `def` as it was.
    assets::Asset<AnimatorFile> source{};
    /// What the game tells it: booleans, triggers, numbers.
    Variables parameters{};
    /// The current state (kAnyAnimatorState before the first update).
    u32 state = kAnyAnimatorState;
    /// The state to enter first instead of the first state of the definition, by name: what a scene file
    /// restores. The system enters it, starting its clips from their beginning, once the definition has it,
    /// and clears it; a name the definition has no state for is logged and the first state is entered.
    std::string resumeState{};
    /// For the system: the version of `source` that `def` was read from.
    u32 sourceVersion = 0;
    /// For the system: whether `def` was read from `source` yet.
    bool sourceRead = false;

    /// The name of the current state; empty before the first update or without a definition.
    [[nodiscard]] std::string_view stateName() const noexcept {
        return def != nullptr && state < def->stateCount() ? std::string_view(def->states()[state].name)
                                                           : std::string_view{};
    }
};

/// Sent when an animator moves to another state.
struct AnimatorStateChanged {
    /// The animator's entity.
    ecs::Entity entity{};
    /// The state it left.
    u32 from = kAnyAnimatorState;
    /// The state it entered.
    u32 to = 0;
};

/// The name the animator system is registered under, to order a game's systems around it.
inline constexpr std::string_view kAnimatorSystemName = "teserra.animator";

/// Enters the first state of every Animator, tests its transitions and starts the clips of the state it moves
/// to on the entity's AnimationPlayer and SkeletalPlayer (crossfading when the transition asks). A player the
/// entity lacks is skipped; a player whose new state has no clip of its kind stops, and what it showed last
/// stays. An entity with neither player is left alone.
/// An Animator with a `source` first takes its definition from the file when that is new (AnimatorContext).
/// Registered by Scene in Update, before the property and skeletal animation systems.
void animatorSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Animator, "Animator");
