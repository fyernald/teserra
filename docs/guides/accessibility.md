# Accessibility checklist for game makers

Players need larger text, other colors, less motion, other controls or sound shown as text. The engine does part of that for every game; the rest is a game's own choices. This page lists both, with the setting or call for each (#610, #747).

Where a setting is in `AccessibilitySettings` (`app.accessibility()`), it is also a console variable that is saved with the player's other settings (`consoleConfigFile`), so an options screen, a config file and `--set access.shake=0` all reach the same place. See [ecs.md](../architecture/ecs.md#accessibility).

## What the engine does

| Need | Setting or call | Notes |
|---|---|---|
| Larger UI and text | `AccessibilitySettings::uiScale` (0.5 to 3), `access.uiscale` | Every anchor, container and text follows; `UiSettings::integerScale` still rounds down to whole pixels. Lay the UI out in UI units and leave room for 2x. |
| Less camera shake, calmer text effects | `AccessibilitySettings::shake` (0 to 1), `access.shake` | Scales `CameraShake` when the frame is extracted, and the `[wave]` and `[shake]` of a text (0 stops a `[rainbow]` too); the game's trauma values stay as they were. |
| Fewer flashes | `AccessibilitySettings::flash` (0 to 1), `access.flash` | Scales `SpriteRenderer::flash`. |
| No fast full-screen flashes | Always on: `kMinTransitionSeconds` | A scene fade (`App::transitionTo()`) lasts at least a third of a second, so the engine's own full-screen effects stay within three flashes a second whatever the game asks for (ADR-0037). It is not a setting. |
| No lens effects | `AccessibilitySettings::lensEffects`, `access.lens` | Switches chromatic aberration and distortion (shockwaves, heat haze) off. |
| Fewer particles | `AccessibilitySettings::particles` (0 to 1), `access.particles` | The share of the rate and of the bursts of every `ParticleEmitter` that is emitted; particles that are alive stay. |
| All of the above | `AccessibilitySettings::reducedMotion()` | A preset for players who want less motion: no shake, flashes and particles at a quarter, no lens effects. |
| Sounds and speech as text | `AccessibilitySettings::captions`, `access.captions`; `CaptionQueue::show()` | Off by default. A game calls `show(text, speaker, direction, seconds)` when a sound or a line starts and draws `CaptionQueue` itself; `captionDirection()` gives left, right, front or behind. |
| Colorblind players | `AccessibilitySettings::colorblind` and `colorblindStrength`, `access.colorblind` | A correction over the final picture ([renderer.md](../architecture/renderer.md#post-processing)). For testing, `PostProcess::colorVision` with `correct` off simulates what such a player sees. |
| Faint text | `AccessibilitySettings::highContrast`, `access.contrast` | Every UI `Text` under 7 : 1 against the sprites behind it is drawn black or white, whichever stands out more (its alpha stays, the game's color is not changed). It does not change the sprites, so give panels solid tints; a text over a picture is measured by the tint alone. |
| Other controls | `InputActions::bind()`, `clear()`, `resetToDefaults()`, `captureSource()`; `engine::saveInputBindings()` and `loadInputBindings()` | Read actions, not keys, so every button can be rebound and the bindings survive a restart ([platform-abstraction.md](../architecture/platform-abstraction.md#interfaces)). The `input_actions` example has a rebind screen. |
| Holding a button is hard | `InputActions::setBehavior(id, {.toggle = true})` | A press flips the action, so "sprint" or "aim" needs no held key. |
| Slips of the finger | `ButtonBehavior::holdSeconds` | A confirm that only counts after being held; `ActionState::holdProgress` fills a ring. |
| Mouse only, keyboard only, gamepad only | UI focus navigation (`UiFocus`, `UiButton`) | A menu built from the UI widgets works with all three. |
| Languages and fonts | `Localizer`, `LocalizedText`, `Font::setFallbacks()` | Text in a player's language and script ([ecs.md](../architecture/ecs.md#localization)). |

## What stays the game's job

The engine limits what it draws itself: shake, the flash of a sprite, the lens effects and the rate of its scene fades. It cannot know what a game means by a color or a flash. Check these in the game:

- **Color carries no meaning alone.** A health bar, a team or a pickup that differs only by red against green needs a shape, a label or a pattern as well. Look at the game with `PostProcess::colorVision` set to each of the three kinds, with `correct` off.
- **Your own flashes.** A light that blinks, a full-screen white frame or fast alternating colors from your own effects, shaders or particles are not limited by `flash` (it only scales `SpriteRenderer::flash`). Keep them under three a second, and scale them with `accessibility.flash` yourself.
- **Your own shake and motion.** Camera movement that is not `CameraShake` (a tween of the camera, a parallax scroll, a spin) needs its own switch; read `accessibility.shake` and `accessibility.lensEffects` for it.
- **Text in images.** Words drawn into a texture are not translated, not scaled with `uiScale` and not read by a screen reader. Use `Text`.
- **Timing.** A quick-time event, a short window to press a button or a hold that must be kept up needs a setting that lengthens or removes it; `setBehavior()` does the input half.
- **Contrast and size.** Small text over a busy picture is hard to read for many players. Give text a dark panel or an outline (`Font::setOutline()`), and test the UI at `uiScale` 2. The debug UI's **UI contrast** window lists the UI texts under 4.5 : 1 (3 : 1 for text of 24 units or more) against the sprite behind them (`collectContrastIssues()`, `contrastRatio()`).
- **Sound.** Put every sound that carries information (a warning, a hit, an enemy behind the player) in `CaptionQueue`, and give the player a volume for each audio bus.
- **An options screen.** Offer these settings in the game, in one place, early, and save them. The `accessibility` example is such a screen for every setting of this page (sliders, toggles and two presets, saved through `consoleConfigFile`); `input_actions` and `dialogue` show a saved rebind screen and saved flags.

## Checking a game

1. Play with `--set access.shake=0 --set access.flash=0 --set access.lens=off`: nothing should still shake, flash or bend.
2. Play with `--set access.uiscale=2`: nothing should be cut off or overlap.
3. Turn `PostProcess::colorVision` on for protanopia, deuteranopia and tritanopia (the debug UI's Renderer window has it): can you still tell everything apart?
4. Turn captions on and play with the sound off.
5. Open the rebind screen, rebind every action and restart: are the bindings still there? Can you finish the game with one hand, or with a gamepad alone?
