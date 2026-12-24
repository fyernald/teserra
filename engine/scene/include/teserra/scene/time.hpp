#pragma once

// The Time resource of every scene (docs/architecture/ecs.md#scenes-own-worlds).

#include <teserra/core/types.hpp>

#include <algorithm>

namespace teserra::scene {

/// Frame timing as a scene sees it; a resource of every Scene's World. The App advances the active scene's
/// Time once per frame, so a scene that is not active keeps its own play time.
///
///     transform.position.x += speed * world.resource<scene::Time>().deltaSeconds();
///
/// Game time can be slowed, stopped for a menu or frozen for a moment on a hit, while real time keeps
/// running:
///
///     time.setTimeScale(0.0F);  // paused: deltaSeconds() is 0, unscaledDeltaSeconds() is not
///     time.hitStop(0.05F);      // 50 ms of frozen game time, then on by itself
class Time {
public:
    /// Seconds of game time since the previous frame: the real time scaled by timeScale(), and 0 while a
    /// hit-stop holds. What gameplay, tweens, animations and particles run on.
    [[nodiscard]] f32 deltaSeconds() const noexcept { return m_deltaSeconds; }
    /// Real seconds since the previous frame, whatever the time scale: for menus, UI and screen effects.
    [[nodiscard]] f32 unscaledDeltaSeconds() const noexcept { return m_unscaledDeltaSeconds; }
    /// How fast game time runs: 1 is real time, 0 stops it.
    [[nodiscard]] f32 timeScale() const noexcept { return m_timeScale; }
    /// Sets timeScale() from the next frame; negative values count as 0.
    void setTimeScale(f32 scale) noexcept { m_timeScale = std::max(scale, 0.0F); }
    /// Freezes game time for `seconds` of real time, from the next frame; the longer of a running hit-stop
    /// and this one holds.
    void hitStop(f32 seconds) noexcept { m_hitStopSeconds = std::max(m_hitStopSeconds, seconds); }
    /// Real seconds the current hit-stop still holds; 0 without one.
    [[nodiscard]] f32 hitStopSeconds() const noexcept { return m_hitStopSeconds; }
    /// Seconds of one fixed step, for code that runs in fixed steps.
    [[nodiscard]] f32 fixedStepSeconds() const noexcept { return m_fixedStepSeconds; }
    /// How far this frame is from the last fixed step to the next one, from 0 to 1: drawing uses it to put
    /// what moves in fixed steps between two of them (StepMotion2D). 1 in a scene that no App runs, which
    /// draws everything where the last step put it.
    [[nodiscard]] f32 fixedStepFraction() const noexcept { return m_fixedStepFraction; }
    /// Seconds of game time this scene was active for, up to and including this frame.
    [[nodiscard]] f64 elapsedSeconds() const noexcept { return m_elapsedSeconds; }
    /// Frames this scene was active for, including this one.
    [[nodiscard]] u64 frame() const noexcept { return m_frame; }

    /// Sets fixedStepFraction(), limited to 0 to 1. Called by the App once it knows a frame's fixed steps.
    void setFixedStepFraction(f32 fraction) noexcept {
        m_fixedStepFraction = std::clamp(fraction, 0.0F, 1.0F);
    }

    /// Starts a frame of `realSeconds` of real time. Called by the App for the active scene, once per frame.
    void advance(f32 realSeconds, f32 fixedStepSeconds) noexcept {
        const f32 frozen = std::min(m_hitStopSeconds, realSeconds);
        m_hitStopSeconds -= frozen;
        m_unscaledDeltaSeconds = realSeconds;
        m_deltaSeconds = (realSeconds - frozen) * m_timeScale;
        m_fixedStepSeconds = fixedStepSeconds;
        m_elapsedSeconds += m_deltaSeconds;
        ++m_frame;
    }

private:
    f32 m_deltaSeconds = 0.0F;
    f32 m_unscaledDeltaSeconds = 0.0F;
    f32 m_timeScale = 1.0F;
    f32 m_hitStopSeconds = 0.0F;
    f32 m_fixedStepSeconds = 0.0F;
    f32 m_fixedStepFraction = 1.0F;
    f64 m_elapsedSeconds = 0.0;
    u64 m_frame = 0;
};

} // namespace teserra::scene
