#pragma once

// Tweens (docs/architecture/ecs.md#tweens): a Tween component moves properties of its entity from one value
// to another over time, along an easing curve. One system updates every tween in Update, on the scene's Time.
//
//   Tween tween;
//   tween.add(TweenTrack::scale(Vec3{1.4F}, Vec3{1.0F}, 0.2F, Ease::BackOut));         // a pop
//   tween.add(TweenTrack::textColor(white, clear, 0.4F).delayed(0.3F));                // then a fade
//   ctx.commands().add<Tween>(entity, tween);

#include <teserra/core/easing.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <array>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// What a tween track writes.
enum class TweenTarget : u8 {
    Position,    ///< Transform::position (x, y, z)
    Scale,       ///< Transform::scale (x, y, z)
    Rotation,    ///< the Transform's rotation around +Z, radians (x)
    SpriteColor, ///< SpriteRenderer::tint (r, g, b, a)
    TextColor,   ///< Text::color (r, g, b, a)
};

/// How a track goes on after its duration.
enum class TweenMode : u8 {
    Once,     ///< ends on `to`, sends TweenFinished and frees its slot
    Loop,     ///< starts over from `from`
    PingPong, ///< back to `from`, then forwards again
};

/// One property moving from `from` to `to`.
struct TweenTrack {
    /// The property the track writes.
    TweenTarget target = TweenTarget::Position;
    /// The curve from `from` to `to`.
    Ease ease = Ease::Linear;
    /// What the track does after its duration.
    TweenMode mode = TweenMode::Once;
    /// The ends, in the components the target uses.
    Vec4 from{0.0F};
    /// The value it ends on, in the components the target uses.
    Vec4 to{0.0F};
    /// Seconds from `from` to `to`; 0 or less ends at once.
    f32 duration = 0.25F;
    /// Seconds before it starts; the property holds `from` meanwhile.
    f32 delay = 0.0F;
    /// Seconds since the track was added, the delay included.
    f32 time = 0.0F;
    /// Runs on real time (Time::unscaledDeltaSeconds()): menus and UI over a paused or frozen game.
    bool unscaled = false;

    /// A copy that starts after `seconds`.
    [[nodiscard]] TweenTrack delayed(f32 seconds) const noexcept {
        TweenTrack track = *this;
        track.delay = seconds;
        return track;
    }
    /// A copy that runs on real time.
    [[nodiscard]] TweenTrack onRealTime() const noexcept {
        TweenTrack track = *this;
        track.unscaled = true;
        return track;
    }
    /// A copy with another mode.
    [[nodiscard]] TweenTrack repeating(TweenMode repeat) const noexcept {
        TweenTrack track = *this;
        track.mode = repeat;
        return track;
    }

    /// A track that moves the position.
    [[nodiscard]] static TweenTrack position(Vec3 from, Vec3 to, f32 duration,
                                             Ease curve = Ease::Linear) noexcept {
        return {.target = TweenTarget::Position,
                .ease = curve,
                .from = {from, 0.0F},
                .to = {to, 0.0F},
                .duration = duration};
    }
    /// A track that changes the scale.
    [[nodiscard]] static TweenTrack scale(Vec3 from, Vec3 to, f32 duration,
                                          Ease curve = Ease::Linear) noexcept {
        return {.target = TweenTarget::Scale,
                .ease = curve,
                .from = {from, 0.0F},
                .to = {to, 0.0F},
                .duration = duration};
    }
    /// A track that turns the entity around +Z, in radians.
    [[nodiscard]] static TweenTrack rotation(f32 from, f32 to, f32 duration,
                                             Ease curve = Ease::Linear) noexcept {
        return {.target = TweenTarget::Rotation,
                .ease = curve,
                .from = Vec4{from},
                .to = Vec4{to},
                .duration = duration};
    }
    /// A track that changes the tint of the sprite.
    [[nodiscard]] static TweenTrack spriteColor(Color from, Color to, f32 duration,
                                                Ease curve = Ease::Linear) noexcept {
        return {.target = TweenTarget::SpriteColor,
                .ease = curve,
                .from = {from.r, from.g, from.b, from.a},
                .to = {to.r, to.g, to.b, to.a},
                .duration = duration};
    }
    /// A track that changes the color of the text.
    [[nodiscard]] static TweenTrack textColor(Color from, Color to, f32 duration,
                                              Ease curve = Ease::Linear) noexcept {
        return {.target = TweenTarget::TextColor,
                .ease = curve,
                .from = {from.r, from.g, from.b, from.a},
                .to = {to.r, to.g, to.b, to.a},
                .duration = duration};
    }
};

/// Tracks a Tween holds at most.
inline constexpr usize kMaxTweenTracks = 4;

/// The running tracks of an entity, at most one per target.
struct Tween {
    /// The first `count` are running.
    std::array<TweenTrack, kMaxTweenTracks> tracks{};
    /// How many tracks are running.
    u32 count = 0;

    /// Adds a track, replacing the one of the same target if there is one, so restarting a pop never stacks.
    /// False if all slots are taken by other targets.
    bool add(const TweenTrack& track) noexcept;
    /// Drops the track of `target`, which stays as it is now; false if there is none.
    bool stop(TweenTarget target) noexcept;
    /// Whether a track of `target` is running.
    [[nodiscard]] bool has(TweenTarget target) const noexcept;
};

/// A once-track reached its end.
struct TweenFinished {
    /// The entity that was animated.
    ecs::Entity entity{};
    /// The property whose track ended.
    TweenTarget target = TweenTarget::Position;
};

/// The value of `track` at its time: `from` while delayed, then along its curve.
[[nodiscard]] Vec4 tweenValue(const TweenTrack& track) noexcept;

/// The name the tween system is registered under, to order a game's systems around it.
inline constexpr std::string_view kTweenSystemName = "teserra.tween";

/// Advances every Tween by the Time resource's delta (the real one for unscaled tracks) and writes the
/// properties. Registered by Scene in
/// Update, before the game's systems.
void tweenSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Tween, "Tween");
TESERRA_COMPONENT(teserra::scene::TweenFinished, "TweenFinished");
