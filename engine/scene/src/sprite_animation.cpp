#include <teserra/scene/sprite_animation.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

std::vector<u32> framesNamed(const renderer::SpriteSheet& sheet, std::string_view prefix) {
    return renderer::regionsNamed(sheet, prefix);
}

u32 animationFrame(f32 time, std::span<const f32> durations, AnimationMode mode) noexcept {
    const auto count = static_cast<u32>(durations.size());
    if (count <= 1 || time <= 0.0F) {
        return 0;
    }
    f64 total = 0.0;
    for (const f32 duration : durations) {
        total += static_cast<f64>(duration);
    }
    if (!(total > 0.0)) {
        return 0;
    }
    auto at = static_cast<f64>(time);
    switch (mode) {
        case AnimationMode::Once:
            if (at >= total) {
                return count - 1;
            }
            break;
        case AnimationMode::PingPong: {
            // Up through every frame, then down through the inner ones.
            const f64 inner =
                total - static_cast<f64>(durations.front()) - static_cast<f64>(durations.back());
            at = std::fmod(at, total + inner);
            if (at >= total) {
                at -= total;
                for (u32 index = count - 2; index > 0; --index) {
                    if (at < static_cast<f64>(durations[index])) {
                        return index;
                    }
                    at -= static_cast<f64>(durations[index]);
                }
                return 1;
            }
            break;
        }
        case AnimationMode::Loop:
            at = std::fmod(at, total);
            break;
    }
    for (u32 index = 0; index < count; ++index) {
        if (at < static_cast<f64>(durations[index])) {
            return index;
        }
        at -= static_cast<f64>(durations[index]);
    }
    return count - 1;
}

u32 animationFrame(f32 time, f32 fps, u32 count, AnimationMode mode) noexcept {
    if (count <= 1 || fps <= 0.0F || time <= 0.0F) {
        return 0;
    }
    const f64 steps = std::floor(static_cast<f64>(time) * static_cast<f64>(fps));
    const auto step = static_cast<u64>(steps);
    switch (mode) {
        case AnimationMode::Once:
            return step >= count ? count - 1 : static_cast<u32>(step);
        case AnimationMode::PingPong: {
            // count - 1 steps up, then count - 1 down: 0 1 2 3 2 1 0 1 ...
            const u64 period = (u64{count} - 1) * 2;
            const u64 at = step % period;
            return static_cast<u32>(at < count ? at : period - at);
        }
        case AnimationMode::Loop:
            break;
    }
    return static_cast<u32>(step % count);
}

namespace {

// Whether `time` seconds have shown the last frame for its whole time.
bool hasPlayedThrough(f32 time, f32 fps, u32 count, std::span<const f32> durations) noexcept {
    if (durations.empty()) {
        return static_cast<f64>(time) * static_cast<f64>(fps) >= static_cast<f64>(count);
    }
    f64 total = 0.0;
    for (const f32 duration : durations) {
        total += static_cast<f64>(duration);
    }
    return static_cast<f64>(time) >= total;
}

} // namespace

void spriteAnimationSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    auto& finishedEvents = context.resource<ecs::Events<AnimationFinished>>();
    for (auto [entity, animation, sprite] : context.view<SpriteAnimation, SpriteRenderer>()) {
        // What plays: the clip's, or the component's own fields.
        const assets::Asset<renderer::SpriteSheet>* source = &animation.sheet;
        std::span<const u32> frames = animation.frames;
        std::span<const f32> durations;
        f32 fps = animation.fps;
        AnimationMode mode = animation.mode;
        if (!animation.clip.isNull()) {
            if (!animation.clip.isReady()) {
                continue;
            }
            const renderer::AnimationClip& clip = animation.clip.get();
            source = &clip.sheet;
            frames = clip.frames;
            if (clip.durations.size() == clip.frames.size()) {
                durations = clip.durations;
            }
            fps = clip.fps;
            mode = clip.mode;
        }
        if (!source->isReady()) {
            continue;
        }
        const renderer::SpriteSheet& sheet = source->get();
        const auto count = static_cast<u32>(frames.empty() ? sheet.regions().size() : frames.size());
        if (count == 0) {
            continue;
        }
        if (animation.playing) {
            animation.time += dt * animation.speed;
            animation.frame = durations.empty() ? animationFrame(animation.time, fps, count, mode)
                                                : animationFrame(animation.time, durations, mode);
            if (mode == AnimationMode::Once && hasPlayedThrough(animation.time, fps, count, durations)) {
                animation.playing = false;
                animation.finished = true;
                finishedEvents.send({.entity = entity});
            }
        }
        animation.frame = std::min(animation.frame, count - 1);
        const usize region = frames.empty() ? animation.frame : frames[animation.frame];
        if (region >= sheet.regions().size()) {
            continue; // a frame that names no region of this sheet
        }
        // Copying an asset handle touches its reference count: only when the sheet's texture changes.
        if (sprite.texture.handle() != sheet.texture().handle()) {
            sprite.texture = sheet.texture();
        }
        sprite.uv = sheet.uv(region);
        if (animation.setSize) {
            sprite.size = sheet.worldSize(region);
        }
    }
}

} // namespace teserra::scene
