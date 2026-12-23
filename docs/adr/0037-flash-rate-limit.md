# ADR-0037: A fixed flash-rate limit for the engine's full-screen effects

- **Status:** Proposed
- **Date:** 2026-12-15
- **Related:** #610 (accessibility options), #637 (accessibility settings), #752 (scene fade), #612 (transitions), [accessibility guide](../guides/accessibility.md), [ecs.md](../architecture/ecs.md#accessibility)

## Context

#610 asks which effects the engine promises to limit and which are a game's job. Most of that is now built and written down: `AccessibilitySettings` scales the camera shake, sprite flashes, lens effects and particles, and the [accessibility guide](../guides/accessibility.md) lists what stays the game's job, its own flashes among them, to be kept under three a second. One item of #610 is still open: "a hard limit on flash rate for the engine's own effects", which applies whatever the settings are.

Photosensitive seizures are triggered by flashes that cover a large part of the field of view: the common guideline (WCAG 2.3.1, the Harding test) is no more than three flashes in any one second, where a flash is a pair of opposite changes in brightness over a large area. A sprite's hit flash covers a small area; a full-screen effect covers all of it.

The engine draws one full-screen effect on a timer today: the scene fade of `App::transitionTo()` (#752), which darkens the picture to a color and brings it back, one flash per transition. A fade of a few frames to white, or transitions one after another, can go past three a second. #612 plans more transitions (wipes, shader transitions).

## Decision (proposed)

- **The engine limits its own full-screen effects to three flashes a second, always.** It is not a setting and a game cannot turn it off: an unsafe transition is a bug of the engine, not a choice.
- **The scene fade:** a transition lasts at least a third of a second (`kMinTransitionSeconds`); a shorter `SceneTransition::seconds` is lengthened to it, and debug builds log it once. Since a second transition cannot start while one runs, transitions in a row stay within three a second. Every later full-screen transition of #612 goes through the same minimum (the wipe, iris and dissolve of #995 do).
- **Sprite flashes are not limited by rate.** They cover a small area; they stay under `AccessibilitySettings::flash`, which a player can lower to 0.
- **What a game draws itself is the game's job**, as the guide says: its own full-screen colors, shaders, lights and post-process values. The engine does not measure the picture.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **Limit every engine flash, sprites included** | Safest on paper, but a sprite would need a history of its flashes, and a boss hit many times a second would stop flashing, which reads as a bug, for an area too small to matter. |
| **No limit; the guide is the decision** | No work, but an engine transition could then flash at any rate, and #610 promises safe built-in effects. |
| **Measure the brightness of the final picture and damp fast changes** | Would cover the game's own effects too, but costs a pass and a readback every frame and changes a picture a game chose. |
| **A limit the player can switch on** | A player rarely knows they need it before a seizure; the limit must hold by default. |

## Consequences

**Positive**
- No engine transition can flash faster than three times a second, on any game, without a game or a player doing anything.
- The cost is one clamp on a duration.

**Negative / costs**
- A game cannot make a scene fade shorter than a third of a second, even a deliberate cut to white; a hard cut (`scenes().switchTo()` without a fade) is still possible.
- Sprite flashes and the game's own effects are covered only by settings and the guide.

**Follow-up work**
- The minimum in `SceneTransition`, its test, and the guide's "What the engine does" table.
- The same minimum for every transition #612 adds.

## Revisit if

- The engine draws another full-screen effect on a timer (a screen flash, a lightning effect): it gets the same limit.
- Players or a platform holder report flashes from sprites or particles that the settings do not reach.
- A platform's certification asks for a measured limit on the whole picture.
