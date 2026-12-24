#pragma once

// How a clip player's clock moves, shared by the property animation system and the skeletal animation system
// so that both kinds of clip play with the same timing, speed, events, end and crossfade. Private to the
// scene module.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/scene/property_animation.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

namespace teserra::scene::detail {

// How many times `time` is passed by a clock that goes from `from` to `to` in a clip of `duration` that
// repeats (or does not): the number of k >= 0 with from < time + k * duration <= to (forward), or to <= time
// + k * duration < from (backward).
[[nodiscard]] inline u32 eventPasses(f32 time, f32 from, f32 to, f32 duration, bool loops) noexcept {
    constexpr f64 kMaxPasses = 64.0;             // a clip stopped for a minute does not send thousands
    const auto atOrBefore = [&](f32 at) -> f64 { // occurrences at or before `at`
        if (at < time) {
            return 0.0;
        }
        return loops && duration > 0.0F
                   ? std::floor(static_cast<f64>(at - time) / static_cast<f64>(duration)) + 1.0
                   : 1.0;
    };
    const auto before = [&](f32 at) -> f64 { // occurrences strictly before `at`
        if (at <= time) {
            return 0.0;
        }
        return loops && duration > 0.0F ? std::ceil(static_cast<f64>(at - time) / static_cast<f64>(duration))
                                        : 1.0;
    };
    const f64 count = from <= to ? atOrBefore(to) - atOrBefore(from) : before(from) - before(to);
    return static_cast<u32>(std::clamp(count, 0.0, kMaxPasses));
}

// Moves the time of `player` (an AnimationPlayer or a SkeletalPlayer) that plays `clip` on by `dt` seconds of
// game time at its speed: sends the clip's events it passes (once per pass, across the loop point too), wraps
// the time of a clip that loops, and stops a clip that does not at the end it runs into with ClipFinished.
// Marks the player dirty when its time moved.
// `owner` is the clip, shared, which each event keeps.
template <typename Player, typename Clip>
void advanceClip(Player& player, const std::shared_ptr<const Clip>& owner, f32 dt, ecs::Entity entity,
                 ecs::Events<AnimationEvent>& events, ecs::Events<ClipFinished>& finished) {
    const Clip& clip = *owner;
    if (!player.playing || clip.duration() <= 0.0F) {
        return;
    }
    const f32 before =
        player.started ? player.time : (player.speed >= 0.0F ? -1.0e-6F : clip.duration() + 1.0e-6F);
    player.started = true;
    const f32 after = player.time + dt * player.speed; // not wrapped: the events count the loops
    for (const ClipEvent& event : clip.events()) {
        const u32 count = eventPasses(event.time, before, after, clip.duration(), clip.loops());
        for (u32 pass = 0; pass < count; ++pass) {
            events.send({.entity = entity, .name = event.name, .clip = owner});
        }
    }
    player.time = after;
    if (clip.loops()) {
        player.time = std::fmod(player.time, clip.duration());
        if (player.time < 0.0F) {
            player.time += clip.duration();
        }
    } else if (player.speed >= 0.0F ? player.time >= clip.duration() : player.time <= 0.0F) {
        player.time = player.speed >= 0.0F ? clip.duration() : 0.0F; // the end it ran into
        player.playing = false;
        finished.send({.entity = entity});
    }
    player.dirty = true;
}

// Moves the crossfade of `player` on by `dt`: the clip that fades out goes on at its own pace. Returns the
// weight of the clip that fades in (0 to 1, under 1) while the fade lasts; once it is over, drops the clip
// that faded out, marks the player dirty (the last frames are the new clip alone) and returns 1. A player
// that does not fade returns 1 too.
template <typename Player>
[[nodiscard]] f32 advanceBlend(Player& player, f32 dt) noexcept {
    if (player.blendFrom == nullptr) {
        return 1.0F;
    }
    player.blendElapsed += dt;
    player.blendFromTime += dt * player.blendFromSpeed;
    if (player.blendElapsed >= player.blendSeconds) {
        player.blendFrom = nullptr;
        player.dirty = true;
        return 1.0F;
    }
    return player.blendElapsed / player.blendSeconds;
}

} // namespace teserra::scene::detail
