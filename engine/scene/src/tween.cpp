#include <teserra/scene/tween.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#if TESERRA_HAS_RENDERER
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#endif

#include <algorithm>
#include <cmath>

namespace teserra::scene {

namespace {

// The linear progress of a track at `local` seconds after its delay, 0 to 1.
f32 progress(const TweenTrack& track, f32 local) noexcept {
    if (local <= 0.0F) {
        return 0.0F;
    }
    if (!(track.duration > 0.0F)) {
        return 1.0F;
    }
    switch (track.mode) {
        case TweenMode::Once:
            break;
        case TweenMode::Loop:
            return std::fmod(local, track.duration) / track.duration;
        case TweenMode::PingPong: {
            const f32 steps = std::fmod(local, 2.0F * track.duration) / track.duration;
            return steps <= 1.0F ? steps : 2.0F - steps;
        }
    }
    return std::min(local / track.duration, 1.0F);
}

void write(ecs::SystemContext& context, ecs::Entity entity, TweenTarget target, Vec4 value) {
    switch (target) {
        case TweenTarget::Position:
            if (Transform* transform = context.tryGet<Transform>(entity)) {
                transform->position = Vec3{value};
            }
            break;
        case TweenTarget::Scale:
            if (Transform* transform = context.tryGet<Transform>(entity)) {
                transform->scale = Vec3{value};
            }
            break;
        case TweenTarget::Rotation:
            if (Transform* transform = context.tryGet<Transform>(entity)) {
                transform->setRotation2D(value.x);
            }
            break;
        case TweenTarget::SpriteColor:
#if TESERRA_HAS_RENDERER
            if (SpriteRenderer* sprite = context.tryGet<SpriteRenderer>(entity)) {
                sprite->tint = {.r = value.x, .g = value.y, .b = value.z, .a = value.w};
            }
#endif
            break;
        case TweenTarget::TextColor:
#if TESERRA_HAS_RENDERER
            if (Text* text = context.tryGet<Text>(entity)) {
                text->color = {.r = value.x, .g = value.y, .b = value.z, .a = value.w};
            }
#endif
            break;
    }
}

} // namespace

bool Tween::add(const TweenTrack& track) noexcept {
    for (u32 index = 0; index < count; ++index) {
        if (tracks[index].target == track.target) {
            tracks[index] = track;
            return true;
        }
    }
    if (count >= kMaxTweenTracks) {
        return false;
    }
    tracks[count++] = track;
    return true;
}

bool Tween::stop(TweenTarget target) noexcept {
    for (u32 index = 0; index < count; ++index) {
        if (tracks[index].target == target) {
            tracks[index] = tracks[--count];
            return true;
        }
    }
    return false;
}

bool Tween::has(TweenTarget target) const noexcept {
    return std::any_of(tracks.begin(), tracks.begin() + count,
                       [target](const TweenTrack& track) { return track.target == target; });
}

Vec4 tweenValue(const TweenTrack& track) noexcept {
    const f32 eased = ease(track.ease, progress(track, track.time - track.delay));
    // Exact at both ends, which from + (to - from) * t is not.
    return (track.from * (1.0F - eased)) + (track.to * eased);
}

void tweenSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    const f32 dt = time.deltaSeconds();
    const f32 realDt = time.unscaledDeltaSeconds();
    auto& finished = context.resource<ecs::Events<TweenFinished>>();
    for (auto [entity, tween] : context.view<Tween>()) {
        u32 index = 0;
        while (index < tween.count) {
            TweenTrack& track = tween.tracks[index];
            track.time += track.unscaled ? realDt : dt;
            // Repeating tracks keep their time within one period, so it never loses precision.
            if (track.mode != TweenMode::Once && track.duration > 0.0F) {
                const f32 period = track.mode == TweenMode::PingPong ? 2.0F * track.duration : track.duration;
                if (track.time - track.delay >= period) {
                    track.time = track.delay + std::fmod(track.time - track.delay, period);
                }
            }
            write(context, entity, track.target, tweenValue(track));
            const bool done =
                track.mode == TweenMode::Once && track.time - track.delay >= std::max(track.duration, 0.0F);
            if (done) {
                const TweenTarget target = track.target;
                tween.tracks[index] = tween.tracks[--tween.count];
                finished.send({.entity = entity, .target = target});
            } else {
                ++index;
            }
        }
    }
}

} // namespace teserra::scene
