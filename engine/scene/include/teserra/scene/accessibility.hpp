#pragma once

// Accessibility settings for the engine's own effects (docs/architecture/ecs.md#accessibility, #637): how
// much of the camera shake, the sprite flashes and the lens effects a player gets. A resource of every scene,
// applied where the frame is extracted, so a game's systems need not know about it: its own components keep
// their values.
//
//   app.accessibility() = scene::AccessibilitySettings::reducedMotion();   // from an options screen

#include <teserra/core/types.hpp>

namespace teserra::scene {

struct AccessibilitySettings {
    /// The share of the camera shake (CameraShake) that moves the view: 0 to 1.
    f32 shake = 1.0F;
    /// The share of a sprite's flash (SpriteRenderer::flash) that is drawn: 0 to 1.
    f32 flash = 1.0F;
    /// Whether the lens effects run: chromatic aberration, and distortion with its shockwaves and heat haze.
    bool lensEffects = true;
    /// Whether captions of sounds and speech are shown (CaptionQueue): off by default, a player turns them
    /// on.
    bool captions = false;
    /// The size of the UI and its text, 0.5 to 3: the App puts it into every scene's UiSettings::userScale.
    f32 uiScale = 1.0F;

    /// The settings for players who want less motion: no shake, flashes at a quarter and no lens effects.
    [[nodiscard]] static constexpr AccessibilitySettings reducedMotion() noexcept {
        return {.shake = 0.0F, .flash = 0.25F, .lensEffects = false, .captions = false, .uiScale = 1.0F};
    }

    friend constexpr bool operator==(const AccessibilitySettings&, const AccessibilitySettings&) = default;
};

} // namespace teserra::scene
