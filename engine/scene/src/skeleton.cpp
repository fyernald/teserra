#include <teserra/scene/skeleton.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>

#include "clip_playback.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace teserra::scene {

using assets::GltfAnimation;
using assets::GltfChannel;
using assets::GltfChannelPath;
using assets::GltfInterpolation;
using assets::GltfJoint;
using assets::GltfModel;
using assets::kNoGltfJoint;

void restPose(const GltfModel& model, std::span<JointPose> pose) noexcept {
    TESERRA_ASSERT(pose.size() == model.joints.size(), "a pose needs one place per joint of its model");
    for (usize index = 0; index < pose.size(); ++index) {
        const GltfJoint& joint = model.joints[index];
        pose[index] =
            JointPose{.translation = joint.translation, .rotation = joint.rotation, .scale = joint.scale};
    }
}

void blendPoses(std::span<const JointPose> from, std::span<const JointPose> to, f32 weight,
                std::span<JointPose> out) noexcept {
    TESERRA_ASSERT(from.size() == to.size() && out.size() == to.size(), "blended poses have the same joints");
    for (usize index = 0; index < out.size(); ++index) {
        const JointPose& a = from[index];
        const JointPose& b = to[index];
        out[index] = JointPose{.translation = math::lerp(a.translation, b.translation, weight),
                               .rotation = math::slerp(a.rotation, b.rotation, weight),
                               .scale = math::lerp(a.scale, b.scale, weight)};
    }
}

void poseJoints(const GltfModel& model, std::span<const JointPose> pose, std::span<Mat4> joints) noexcept {
    TESERRA_ASSERT(pose.size() == model.joints.size() && joints.size() == model.joints.size(),
                   "posing needs one place per joint of the model");
    // Parents come before their children, so a parent's transform is ready when its children need it.
    for (usize index = 0; index < joints.size(); ++index) {
        const GltfJoint& joint = model.joints[index];
        const JointPose& local = pose[index];
        const Mat4 own = joint.parentOffset * math::compose(local.translation, local.rotation, local.scale);
        joints[index] = joint.parent == kNoGltfJoint ? own : joints[joint.parent] * own;
    }
}

namespace {

// Where `time` falls among a channel's keys: the key at or before it, the key after it and how far between
// them (0 to 1). Before the first key and after the last both keys are the same one.
struct KeySpan {
    usize from = 0;
    usize to = 0;
    f32 t = 0.0F;
};

KeySpan locate(std::span<const f32> times, f32 time) noexcept {
    const usize last = times.size() - 1;
    if (time <= times.front()) {
        return {};
    }
    if (time >= times[last]) {
        return {.from = last, .to = last};
    }
    const usize to = static_cast<usize>(std::ranges::upper_bound(times, time) - times.begin());
    const usize from = to - 1;
    const f32 gap = times[to] - times[from];
    return {.from = from, .to = to, .t = gap > 0.0F ? (time - times[from]) / gap : 0.0F};
}

// glTF stores a rotation as x, y, z, w.
Quat toQuat(const Vec4& value) noexcept {
    return Quat{value.w, value.x, value.y, value.z};
}

void apply(const GltfChannel& channel, f32 time, JointPose& pose) noexcept {
    const KeySpan span = locate(channel.times, time);
    const Vec4& from = channel.values[span.from];
    const Vec4& to = channel.values[span.to];
    const bool step = channel.interpolation == GltfInterpolation::Step;
    switch (channel.path) {
        case GltfChannelPath::Translation:
            pose.translation = step ? Vec3(from) : math::lerp(Vec3(from), Vec3(to), span.t);
            break;
        case GltfChannelPath::Rotation:
            pose.rotation = step ? toQuat(from) : math::slerp(toQuat(from), toQuat(to), span.t);
            break;
        case GltfChannelPath::Scale:
            pose.scale = step ? Vec3(from) : math::lerp(Vec3(from), Vec3(to), span.t);
            break;
    }
}

} // namespace

SkeletalClip::SkeletalClip(assets::Asset<GltfModel> model, u32 animation, bool loop,
                           std::vector<ClipEvent> events)
    : m_model(std::move(model)), m_animation(animation), m_loop(loop), m_events(std::move(events)) {
}

Result<SkeletalClip> SkeletalClip::make(assets::Asset<GltfModel> model, std::string_view animation,
                                        bool loop) {
    if (!model.isReady()) {
        return fail(
            ErrorCode::InvalidArgument, Module::Scene,
            "Skeletal clip '{}': the model is not ready (a null asset, still loading or failed to load)",
            animation);
    }
    const std::vector<GltfAnimation>& animations = model.get().animations;
    const auto found = std::ranges::find(animations, animation, &GltfAnimation::name);
    if (found == animations.end()) {
        return fail(ErrorCode::NotFound, Module::Scene,
                    "Skeletal clip '{}': the model has no animation called that", animation);
    }
    std::vector<ClipEvent> events;
    events.reserve(found->events.size());
    for (const assets::GltfEvent& event : found->events) {
        events.push_back(ClipEvent{.time = event.time, .name = event.name});
    }
    const auto index = static_cast<u32>(found - animations.begin());
    return SkeletalClip(std::move(model), index, loop, std::move(events));
}

const GltfAnimation& SkeletalClip::animation() const noexcept {
    return m_model.get().animations[m_animation];
}

std::string_view SkeletalClip::name() const noexcept {
    return animation().name;
}

f32 SkeletalClip::duration() const noexcept {
    return animation().duration;
}

void SkeletalClip::sample(f32 time, std::span<JointPose> pose) const noexcept {
    const GltfModel& model = m_model.get();
    restPose(model, pose);
    const f32 duration = this->duration();
    f32 at = std::clamp(time, 0.0F, duration);
    if (m_loop && duration > 0.0F) {
        at = std::fmod(time, duration);
        if (at < 0.0F) {
            at += duration; // backwards past the start comes back from the end
        }
    }
    for (const GltfChannel& channel : animation().channels) {
        apply(channel, at, pose[channel.joint]);
    }
}

std::optional<u32> Skeleton::findJoint(std::string_view name) const {
    return model.isReady() ? model.get().findJoint(name) : std::nullopt;
}

void Skeleton::resetPose() {
    if (model.isReady() && pose.size() == model.get().joints.size()) {
        restPose(model.get(), pose);
    }
}

namespace {

// Sizes the pose and joints of `skeleton` for its model once the model is ready, in its rest pose, unless
// they already are (or the game resized the pose). Returns the model, or null while it is not ready.
const GltfModel* bindSkeleton(Skeleton& skeleton) {
    if (!skeleton.model.isReady()) {
        return nullptr;
    }
    const GltfModel& model = skeleton.model.get();
    if (skeleton.bound != &model || skeleton.pose.size() != model.joints.size()) {
        // A new model (or a pose the game resized): start from its rest pose. The only allocation, once.
        skeleton.pose.resize(model.joints.size());
        skeleton.joints.resize(model.joints.size());
        restPose(model, skeleton.pose);
        skeleton.bound = &model;
    }
    return &model;
}

// Whether `clip` animates `model`, the model a skeleton is bound to.
bool animates(const SkeletalClip* clip, const GltfModel* model) noexcept {
    return clip != nullptr && model != nullptr && clip->model().isReady() && &clip->model().get() == model;
}

// Makes the clip of the animation that `player` names, from the model of its skeleton, when the model is
// ready and the name or the loop changed since the last time.
void makeNamedClip(SkeletalPlayer& player, const Skeleton& skeleton) {
    if (player.animation.empty() || !skeleton.model.isReady() ||
        (player.animation == player.madeFrom && player.loop == player.madeLoops)) {
        return;
    }
    const bool renamed = player.animation != player.madeFrom;
    const bool first = player.madeFrom.empty();
    player.madeFrom = player.animation;
    player.madeLoops = player.loop;
    Result<SkeletalClip> made = SkeletalClip::make(skeleton.model, player.animation, player.loop);
    if (!made) {
        TESERRA_LOG_WARN(LogCategory::Scene, "A skeletal player was not given its animation: {}",
                         made.error().message);
        return;
    }
    player.clip = std::make_shared<const SkeletalClip>(std::move(*made));
    player.dirty = true;
    if (renamed && !first) {
        player.play(); // another animation starts from its beginning
    }
}

} // namespace

void skeletalAnimationSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    auto& finished = context.resource<ecs::Events<ClipFinished>>();
    auto& events = context.resource<ecs::Events<AnimationEvent>>();
    for (auto [entity, player, skeleton] : context.view<SkeletalPlayer, Skeleton>()) {
        makeNamedClip(player, skeleton);
        const SkeletalClip* clip = player.clip.get();
        if (clip == nullptr) {
            continue;
        }
        detail::advanceClip(player, player.clip, dt, entity, events, finished);
        const f32 weight = detail::advanceBlend(player, dt);
        const GltfModel* model = bindSkeleton(skeleton);
        if (!animates(clip, model)) {
            continue; // the clock runs on; the pose waits for the model, or is not this clip's to write
        }
        if (weight < 1.0F && animates(player.blendFrom.get(), model)) {
            // Both clips are sampled at their own time and mixed joint by joint.
            if (player.fadingPose.size() != skeleton.pose.size()) {
                player.fadingPose.resize(skeleton.pose.size()); // once per model
            }
            player.blendFrom->sample(player.blendFromTime, player.fadingPose);
            clip->sample(player.time, skeleton.pose);
            blendPoses(player.fadingPose, skeleton.pose, weight, skeleton.pose);
            player.posed = model;
            player.dirty = false;
        } else if (player.dirty || weight < 1.0F || player.posed != model) {
            clip->sample(player.time, skeleton.pose);
            player.posed = model;
            player.dirty = false;
        }
    }
}

void skeletonSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    for (auto [entity, skeleton] : context.view<Skeleton>()) {
        if (const GltfModel* model = bindSkeleton(skeleton); model != nullptr) {
            poseJoints(*model, skeleton.pose, skeleton.joints);
        }
    }
}

} // namespace teserra::scene
