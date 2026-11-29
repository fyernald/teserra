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
    std::vector<u32> frames;
    const auto regions = sheet.regions();
    for (usize index = 0; index < regions.size(); ++index) {
        if (std::string_view(regions[index].name).starts_with(prefix)) {
            frames.push_back(static_cast<u32>(index));
        }
    }
    return frames;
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

void spriteAnimationSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    auto& finishedEvents = context.resource<ecs::Events<AnimationFinished>>();
    for (auto [entity, animation, sprite] : context.view<SpriteAnimation, SpriteRenderer>()) {
        if (!animation.sheet.isReady()) {
            continue;
        }
        const renderer::SpriteSheet& sheet = animation.sheet.get();
        const auto count =
            static_cast<u32>(animation.frames.empty() ? sheet.regions().size() : animation.frames.size());
        if (count == 0) {
            continue;
        }
        if (animation.playing) {
            animation.time += dt * animation.speed;
            animation.frame = animationFrame(animation.time, animation.fps, count, animation.mode);
            if (animation.mode == AnimationMode::Once &&
                static_cast<f64>(animation.time) * static_cast<f64>(animation.fps) >=
                    static_cast<f64>(count)) {
                animation.playing = false;
                animation.finished = true;
                finishedEvents.send({.entity = entity});
            }
        }
        animation.frame = std::min(animation.frame, count - 1);
        const usize region = animation.frames.empty() ? animation.frame : animation.frames[animation.frame];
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
