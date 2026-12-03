# ADR-0032: Game UI as entities, anchored rects in a UI view after the scene

- **Status:** Accepted
- **Date:** 2026-12-03
- **Related:** #431, #432, #433, #427 (showcase epic), [ADR-0013 Dear ImGui for debug UI](0013-dear-imgui-debug-ui-and-editor.md), [ADR-0024 conventions](0024-coordinate-conventions.md), [renderer](../architecture/renderer.md)

## Context

Games need HUDs, menus and cards that stick to the screen's edges, scale with the window and react to the mouse, the keyboard and a gamepad. Today game UI is world-space `Text` parented to a camera: nothing anchors, scales or hit-tests. Dear ImGui is for debug tools only (ADR-0013). The showcase wants hundreds of widgets changing every frame, so the UI must be cheap and batch with sprites.

## Decision

- **Retained, as ECS entities.** A UI element is an entity with a `UiRect`; images are its `SpriteRenderer`, labels its `Text`, and widgets are components on top. Hierarchy is the existing `Parent`/`Children`. Game code changes components; systems do the rest.
- **UI space** has its origin at the bottom-left of the screen and +Y up (ADR-0024, like the world), in UI units. One unit is one pixel at a reference height (default 720): the scale is `output height / reference height`, optionally rounded down to a whole number for pixel art. Width follows the window's aspect.
- **Layout:** a `UiRect` has anchors (min and max, 0 to 1 of its parent's rect or of the screen), a pivot, a position (the pivot's offset from the anchors) and a size added to the anchored span. Resolving walks the hierarchy top-down. The entity's `Transform`, if any, is a visual offset, scale and rotation around the pivot applied after layout and inherited by children, so tweens animate UI without touching layout. A rect may clip its children; clipping cuts axis-aligned quads on the CPU, so batches need no scissor state.
- **Drawing:** UI items go into their own list of the frame packet with their own view, drawn by the sprite pass **after** the scene is composited into the output, at the output's resolution. Camera shake, zoom and a fixed-resolution scene target never affect it. Order: the rect's layer, then depth in the hierarchy.
- **Input:** a hit test finds the topmost visible, input-blocking rect under the mouse, with clipping, and puts it with an "over UI" flag in a resource, so game code ignores clicks the UI takes. Keyboard and gamepad navigation move a focus between buttons (#432).
- It lives in the **scene** module (the components and systems) and the **renderer** (the extra list and view). No new dependency.

## Alternatives considered

| Option | Why not |
|---|---|
| Immediate mode (a `ui.button()` API each frame) | Little state to keep in sync, but it forks input handling and layout from the ECS, makes animation and tooling harder, and the debug UI already covers immediate needs. |
| Dear ImGui styled as game UI | Not built for animated, art-driven game UI, and the editor owns it (ADR-0013). |
| A third-party UI library (RmlUi, Nuklear) | A large dependency with its own rendering and asset model, for needs this small. |
| UI as world sprites on the camera (today) | No anchoring, scaling or hit testing, and shake and scene resolution affect it. |
| A top-left origin, y down | The usual UI convention, but it would fork sprite and text placement, which assume +Y up. |

## Consequences

**Positive**
- UI uses the same entities, components, tweens, events, batching and text as the game.
- The overlay view keeps UI sharp over a low-resolution pixel-art scene.

**Negative / costs**
- A retained UI needs game code to create, update and destroy entities for what changes.
- No flex or grid layout; lists are positioned by the game.
- Rotated children of a clipping rect are not clipped.

**Follow-up work**
- #431 the layer, #432 widgets, #433 Lantern Rush's screens.

## Revisit if

- Games need long scrolling lists (virtualized layout) or text input.
- Layout by hand becomes the main cost of making screens: containers (rows, columns, grids).
