#pragma once

// Sprite animation (#416): a SpriteAnimation component flips its entity's SpriteRenderer through frames of a
// sprite sheet at a frame rate, looping, once or back and forth. The animation system runs in PostUpdate and
// writes the sprite's texture, UVs and (by default) size; a one-shot that ends sends AnimationFinished.
//
//   const Asset<SpriteSheet> hero = assets.load<SpriteSheet>("assets://hero.tsheet");
//   level.add<SpriteRenderer>(entity);
//   level.add<SpriteAnimation>(entity, SpriteAnimation{.sheet = hero,
//                                                      .frames = framesNamed(hero.get(), "walk"),
//                                                      .fps = 12.0F});
//   ...
//   ctx.tryGet<SpriteAnimation>(entity)->play(); // from the first frame again
//
// Or an artist keeps the timing in a file (renderer::AnimationClip, docs/architecture/assets.md):
//
//   level.add<SpriteAnimation>(entity,
//                              SpriteAnimation{.clip =
//                              assets.load<AnimationClip>("assets://walk.tanim")});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/animation_clip.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/render_enum_names.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// How an animation goes on after its last frame: Loop, Once (which sends AnimationFinished) or PingPong.
using AnimationMode = renderer::AnimationMode;

/// Flips the entity's SpriteRenderer through frames of a sprite sheet.
struct SpriteAnimation {
    /// A clip from a file. When set, the sheet, frames, durations, rate and mode come from it and are read
    /// every frame, so a hot-reloaded clip shows at once; the fields below that name them are ignored. A clip
    /// that is not ready leaves the sprite alone.
    assets::Asset<renderer::AnimationClip> clip{};
    /// The sheet; one that is not ready leaves the sprite alone.
    assets::Asset<renderer::SpriteSheet> sheet{};
    /// The frames, as region indices of the sheet, in order; empty plays every region in order.
    std::vector<u32> frames{};
    /// The frame rate, for frames without a duration of their own.
    f32 fps = 10.0F;
    /// What the animation does after its last frame.
    AnimationMode mode = AnimationMode::Loop;
    /// Whether the animation advances.
    bool playing = true;
    /// A multiplier on the frame rate.
    f32 speed = 1.0F;
    /// Writes the sprite's size from the frame's size in world units; false leaves the size to the game.
    bool setSize = true;

    /// Seconds played (scaled by speed) and the current frame, an index into `frames`.
    f32 time = 0.0F;
    /// The current frame, an index into `frames`.
    u32 frame = 0;
    /// A one-shot reached its last frame.
    bool finished = false;

    /// Starts over from the first frame.
    void play() noexcept {
        time = 0.0F;
        frame = 0;
        playing = true;
        finished = false;
    }
};

/// A one-shot animation (AnimationMode::Once) reached its last frame.
struct AnimationFinished {
    /// The entity whose animation ended.
    ecs::Entity entity{};
};

/// The indices of the regions of `sheet` whose names start with `prefix`, in the sheet's order:
/// framesNamed(sheet, "walk") for "walk0", "walk1", ... (renderer::regionsNamed()).
[[nodiscard]] std::vector<u32> framesNamed(const renderer::SpriteSheet& sheet, std::string_view prefix);

/// The frame index (into the frames) that `time` seconds at `fps` show, for `count` frames in `mode`; for
/// Once, the last frame from the end on.
[[nodiscard]] u32 animationFrame(f32 time, f32 fps, u32 count, AnimationMode mode) noexcept;

/// The same for frames that each show for their own time: `durations` holds one per frame, in seconds.
[[nodiscard]] u32 animationFrame(f32 time, std::span<const f32> durations, AnimationMode mode) noexcept;

/// The name the sprite animation system is registered under, to order a game's systems around it.
inline constexpr std::string_view kSpriteAnimationSystemName = "teserra.sprite_animation";

/// Advances every playing SpriteAnimation and writes its entity's SpriteRenderer. Registered by Scene in
/// PostUpdate.
void spriteAnimationSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::SpriteAnimation, "SpriteAnimation");
TESERRA_FIELDS(teserra::scene::SpriteAnimation, mode, fps, playing, speed, setSize);
TESERRA_COMPONENT(teserra::scene::AnimationFinished, "AnimationFinished");
