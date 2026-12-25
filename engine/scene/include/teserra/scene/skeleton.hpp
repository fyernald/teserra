#pragma once

// Skeletons (docs/architecture/ecs.md#skeletons, ADR-0038, part of #589): a character whose bones bend, from
// a glTF model (assets::GltfModel). A Skeleton component holds the model and the pose of its joints, the
// local transform of each joint; the skeleton system works out every joint's transform in the model's space
// from the pose, in one pass in joint order, so a bone is not an entity. A skeletal clip is one animation of
// the model, sampled into a pose.
//
//   const Asset<GltfModel> hero = assets.load<GltfModel>("assets://characters/hero.glb");
//   level.add<Skeleton>(entity, Skeleton{.model = hero});
//   ...
//   const Result<SkeletalClip> run = SkeletalClip::make(hero, "run"); // once the model is ready
//   Skeleton& skeleton = level.world().get<Skeleton>(entity);
//   run->sample(time, skeleton.pose);                                  // the pose at `time`
//   const std::optional<u32> hand = skeleton.findJoint("hand.R");
//   const Mat4 inModel = skeleton.joints[*hand];                         // after the skeleton system ran
//
// A SkeletalPlayer plays a clip on the entity's skeleton with the timing, speed, events and crossfades of an
// AnimationPlayer, and an Animator state can name a skeletal clip, so a character's state machine does not
// care which kind of clip it plays:
//
//   level.add<SkeletalPlayer>(entity, SkeletalPlayer{std::make_shared<SkeletalClip>(*run)});
//
// Needs the assets module (the model is a glTF asset).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/gltf.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/property_animation.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Where a joint is relative to its parent: its translation, rotation and scale, as glTF gives a node's.
struct JointPose {
    /// Where the joint is in its parent's space.
    Vec3 translation{0.0F};
    /// A unit quaternion.
    Quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
    /// The joint's scale along its own axes.
    Vec3 scale{1.0F};
};

/// Writes the rest pose of `model` into `pose`, one per joint of the model; `pose` must have that many.
void restPose(const assets::GltfModel& model, std::span<JointPose> pose) noexcept;

/// One animation of a model, which a skeleton plays: the keys of its joints over a duration, and its events.
/// Copies share the model.
class SkeletalClip {
public:
    /// The animation called `animation` of `model`, which must be ready. Errors: InvalidArgument for a model
    /// that is not ready; NotFound for a model without that animation (the message names both).
    [[nodiscard]] static Result<SkeletalClip> make(assets::Asset<assets::GltfModel> model,
                                                   std::string_view animation, bool loop = true);

    /// The model the clip animates.
    [[nodiscard]] const assets::Asset<assets::GltfModel>& model() const noexcept { return m_model; }
    /// The animation's name.
    [[nodiscard]] std::string_view name() const noexcept;
    /// Seconds: the time of the animation's last key.
    [[nodiscard]] f32 duration() const noexcept;
    /// Whether it starts over after its end.
    [[nodiscard]] bool loops() const noexcept { return m_loop; }
    /// The animation's events (its `extras.events`), by time.
    [[nodiscard]] const std::vector<ClipEvent>& events() const noexcept { return m_events; }

    /// Writes the pose at `time` (clamped to the clip, or wrapped for a clip that loops) into `pose`, one per
    /// joint of the model: the rest pose, then the value of each channel at that time. Between two linear
    /// keys a translation or scale is interpolated linearly and a rotation spherically; a step key holds
    /// until the next. Before its first key a channel holds the first value, after its last key the last.
    /// Asserts that `pose` has a joint for each of the model's. Allocates nothing.
    void sample(f32 time, std::span<JointPose> pose) const noexcept;

private:
    SkeletalClip(assets::Asset<assets::GltfModel> model, u32 animation, bool loop,
                 std::vector<ClipEvent> events);

    [[nodiscard]] const assets::GltfAnimation& animation() const noexcept;

    assets::Asset<assets::GltfModel> m_model;
    u32 m_animation = 0;
    bool m_loop = true;
    std::vector<ClipEvent> m_events;
};

/// The bones of an entity: a glTF model, the pose of its joints and where each joint is in the model's space.
/// The model's space is the entity's local space: the entity's GlobalTransform places the model in the world.
struct Skeleton {
    /// The model whose skin this is. A skeleton whose model is not ready has no joints yet.
    assets::Asset<assets::GltfModel> model{};
    /// The local transform of each joint, in the model's joint order: the rest pose once the model is ready,
    /// then whatever a clip or the game writes. The skeleton system sizes it.
    std::vector<JointPose> pose{};
    /// The transform of each joint in the model's space, from `pose`: written by the skeleton system, read by
    /// skinning and by code that needs a bone's place (a sword in the hand).
    std::vector<Mat4> joints{};

    /// The index of the joint named `name`, or std::nullopt (also while the model is not ready).
    [[nodiscard]] std::optional<u32> findJoint(std::string_view name) const;
    /// Puts every joint back in the rest pose; does nothing while the model is not ready.
    void resetPose();

    /// For the system: the model that `pose` and `joints` were sized for.
    const assets::GltfModel* bound = nullptr;
};

/// Mixes two poses of one model joint by joint into `out`: `weight` 0 is `from`, 1 is `to`. Translations and
/// scales are interpolated linearly and rotations spherically, the shorter way round. The three must have the
/// same size; `out` may be `from` or `to`.
void blendPoses(std::span<const JointPose> from, std::span<const JointPose> to, f32 weight,
                std::span<JointPose> out) noexcept;

/// Works out each joint's transform in the model's space into `joints`: a joint's parent's transform (or, for
/// a root, none), then the nodes between them (GltfJoint::parentOffset), then the joint's own pose. `pose`
/// and `joints` must have a place for each of the model's joints.
void poseJoints(const assets::GltfModel& model, std::span<const JointPose> pose,
                std::span<Mat4> joints) noexcept;

/// Plays a skeletal clip on the Skeleton of its entity, as an AnimationPlayer plays a property clip: the same
/// clock, speed, events (AnimationEvent), end (ClipFinished) and crossfade. The clip's model must be the
/// skeleton's; a clip of another model, or a skeleton whose model is not ready yet, is not posed (the clock
/// still runs).
struct SkeletalPlayer {
    /// The clip that plays; null plays nothing and leaves the pose alone.
    std::shared_ptr<const SkeletalClip> clip{};
    /// The name of a glTF animation of the skeleton's model to play, instead of a `clip` made in code (#868):
    /// the skeletal animation system makes the clip once the model is ready, and again when the name (or
    /// `loop`) changes, so a scene file can say what plays. A new name starts the animation over; a name the
    /// model does not have is logged once and leaves the clip as it was. Empty leaves `clip` to the game.
    std::string animation{};
    /// Whether the clip made from `animation` loops.
    bool loop = true;
    /// Seconds into the clip.
    f32 time = 0.0F;
    /// Multiplies the scene's game time; negative plays backwards.
    f32 speed = 1.0F;
    /// Whether the clock runs: false once a clip that does not loop reached its end, or after pause().
    bool playing = true;

    /// Starts the clip over from its start (its end, playing backwards).
    void play() noexcept {
        time = speed < 0.0F && clip != nullptr ? clip->duration() : 0.0F;
        playing = true;
        started = false;
    }
    /// Stops the clock; the pose holds.
    void pause() noexcept { playing = false; }
    /// Runs the clock again from where it stopped.
    void resume() noexcept { playing = true; }
    /// Jumps to `seconds` (the next update shows it, even paused).
    void seek(f32 seconds) noexcept {
        time = seconds;
        dirty = true;
    }

    /// A clip that is fading out while `clip` fades in: it plays on at its own pace for `blendSeconds`, and
    /// the two poses are blended joint by joint (blendPoses). Set by the Animator, or by a game that blends
    /// by hand.
    std::shared_ptr<const SkeletalClip> blendFrom{};
    /// Seconds into the clip that fades out.
    f32 blendFromTime = 0.0F;
    /// The speed of the clip that fades out.
    f32 blendFromSpeed = 1.0F;
    /// How long the fade lasts.
    f32 blendSeconds = 0.0F;
    /// How long it has lasted so far.
    f32 blendElapsed = 0.0F;

    /// Fades into `next` over `seconds` from the clip that plays now, starting `next` from its beginning.
    void crossfadeTo(std::shared_ptr<const SkeletalClip> next, f32 seconds) {
        blendFrom = seconds > 0.0F ? clip : nullptr;
        blendFromTime = time;
        blendFromSpeed = speed;
        blendSeconds = seconds;
        blendElapsed = 0.0F;
        clip = std::move(next);
        play();
    }

    /// For the system: the animation that `clip` was last made from, and whether it loops.
    std::string madeFrom{};
    /// For the system: whether the clip made from `animation` looped.
    bool madeLoops = true;
    /// For the system: a seek or a clip that was not shown yet.
    bool dirty = true;
    /// For the system: whether the clip began, so that its events at time 0 go off once.
    bool started = false;
    /// For the system: the model the skeleton's pose was last written for.
    const assets::GltfModel* posed = nullptr;
    /// For the system: the pose of the clip that fades out, sized once per model.
    std::vector<JointPose> fadingPose{};
};

/// The skeletal animation system's name in the scene's schedule, for `before()` and `after()`.
inline constexpr std::string_view kSkeletalAnimationSystemName = "teserra.skeletal_animation";

/// Advances every SkeletalPlayer by the scene's game time and writes its clip's pose into the entity's
/// Skeleton (blended during a crossfade), sizing a skeleton whose model became ready first so that the first
/// frame is already posed. Registered by Scene in Update, after the Animator, so the skeleton system sees the
/// pose in PostUpdate.
void skeletalAnimationSystem(ecs::SystemContext& context);

/// The skeleton system's name in the scene's schedule, for `before()` and `after()`.
inline constexpr std::string_view kSkeletonSystemName = "teserra.skeleton";

/// Sizes the pose and joints of every Skeleton whose model became ready (to the rest pose), and works out its
/// joints' transforms from its pose. Registered by Scene in PostUpdate, so it sees this frame's poses.
void skeletonSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Skeleton, "Skeleton");
TESERRA_FIELDS(teserra::scene::SkeletalPlayer, animation, loop, time, speed, playing);
TESERRA_COMPONENT(teserra::scene::SkeletalPlayer, "SkeletalPlayer");
