#pragma once

// Accessibility settings for the engine's own effects (docs/architecture/ecs.md#accessibility, #637): how
// much of the camera shake, the sprite flashes and the lens effects a player gets. A resource of every scene,
// applied where the frame is extracted, so a game's systems need not know about it: its own components keep
// their values.
//
//   app.accessibility() = scene::AccessibilitySettings::reducedMotion();   // from an options screen

#include <teserra/core/types.hpp>

namespace teserra::scene {

/// AccessibilitySettings::colorblind: no correction.
inline constexpr i32 kColorblindOff = 0;
/// AccessibilitySettings::colorblind: a correction for protanopia.
inline constexpr i32 kColorblindProtanopia = 1;
/// AccessibilitySettings::colorblind: a correction for deuteranopia.
inline constexpr i32 kColorblindDeuteranopia = 2;
/// AccessibilitySettings::colorblind: a correction for tritanopia.
inline constexpr i32 kColorblindTritanopia = 3;

/// What a player changes so that a game is easier to see, hear and read: a resource of every scene, which the
/// App fills from App::accessibility().
struct AccessibilitySettings {
    /// The share of the camera shake (CameraShake) that moves the view, and of the motion of a text's effects
    /// ([wave] and [shake] in its markup): 0 to 1. At 0 a [rainbow] stands still too.
    f32 shake = 1.0F;
    /// The share of a sprite's flash (SpriteRenderer::flash) that is drawn: 0 to 1.
    f32 flash = 1.0F;
    /// Whether the lens effects run: chromatic aberration, and distortion with its shockwaves and heat haze.
    bool lensEffects = true;
    /// Whether captions of sounds and speech are shown (CaptionQueue): off by default, a player turns them
    /// on.
    bool captions = false;
    /// The share of the particles of every emitter that are emitted, 0 to 1 (#754): of its rate and of its
    /// bursts, so a player who wants less motion gets fewer sparks and puffs. Particles that are alive are
    /// not removed.
    f32 particles = 1.0F;
    /// The size of the UI and its text, 0.5 to 3: the App puts it into every scene's UiSettings::userScale.
    f32 uiScale = 1.0F;
    /// The color vision correction (#744) for the player: 0 off, 1 protanopia, 2 deuteranopia, 3 tritanopia
    /// (`kColorblindOff` to `kColorblindTritanopia`). It shifts the colors the player confuses; a game's own
    /// `PostProcess::colorVision` (a simulation for developers) wins while it is enabled.
    i32 colorblind = 0;
    /// How much of the correction is applied, 0 to 1.
    f32 colorblindStrength = 1.0F;
    /// A high-contrast UI (#829): every UI `Text` that has under 7 : 1 against the sprites behind it (see
    /// ui_contrast.hpp) is drawn black or white, whichever stands out more. The text's own color stays as it
    /// was; the sprites behind it are not changed.
    bool highContrast = false;

    /// The settings for players who want less motion: no shake, flashes and particles at a quarter and no
    /// lens effects.
    [[nodiscard]] static constexpr AccessibilitySettings reducedMotion() noexcept {
        return {.shake = 0.0F,
                .flash = 0.25F,
                .lensEffects = false,
                .captions = false,
                .particles = 0.25F,
                .uiScale = 1.0F,
                .colorblind = kColorblindOff,
                .colorblindStrength = 1.0F,
                .highContrast = false};
    }

    /// Whether every setting is equal.
    friend constexpr bool operator==(const AccessibilitySettings&, const AccessibilitySettings&) = default;
};

} // namespace teserra::scene
