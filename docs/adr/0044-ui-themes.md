# ADR-0044: UI themes, a style asset that widgets are given by class name

- **Status:** Accepted
- **Date:** 2026-12-19
- **Related:** #592 (game UI containers, text input and themes), #610 (accessibility options), [ADR-0032 game UI](0032-game-ui.md), [ADR-0039 own file extensions](0039-own-file-extensions.md), [ADR-0025 JSON](0025-json-yyjson.md), [ecs.md](../architecture/ecs.md#ui-containers), [accessibility guide](../guides/accessibility.md)

## Context

The UI has anchors, containers, a dozen widgets and a focus system (ADR-0032 and what followed). It has no look of its own: every widget takes its colors and its picture from components that the game fills in one entity at a time. A `UiButton` carries five colors (`normal`, `hovered`, `pressed`, `focused`, `disabledColor`), a `UiToggle` its `onColor`, a `UiSlider` and a `UiProgressBar` their fills, a nine-slice panel its `UiNineSlice` and a `SpriteRenderer`, and a label its `Text::color` and font. A menu of twenty buttons repeats the same five colors twenty times, and a game that wants to change the look of every button, or offer a dark and a light look, has to find and change them all in code.

#592 lists "themes and styles: one asset that styles every widget, with states" as the last open part of the UI that a game's settings screen needs, and #610 asks for a high-contrast UI. The first slice of high contrast (`AccessibilitySettings::highContrast`, #829) draws faint text black or white at extraction, because there was nothing to switch the look with.

What the solution must do:

- Say how a widget looks in one place, and let one change reach every widget that uses it.
- Cover every state a widget has (normal, hovered, pressed, focused, disabled; on and off for toggles) and the pieces a widget is made of (a tint, a picture with its nine-slice borders, a text color, a font).
- Keep what exists working: a game that sets a widget's colors by hand must keep doing so and win over a theme.
- Be data, not code, so that it can be edited in a text editor now and in the editor later, and reload while the game runs (ADR-0039, the asset hot reload).
- Allow a few looks of one game (dark, light, high contrast, colorblind safe) that the player switches between at run time.

## Decision

### A theme is an asset

A **`scene::UiTheme`** is an asset loaded from a **`.tuitheme`** file (JSON inside, ADR-0025 and ADR-0039), with a loader registered like the other asset types. It holds:

- **`font`**: the default font of the theme's texts, as a path.
- **`colors`**: named color tokens (`"text"`, `"panel"`, `"accent"`, `"danger"`), so that a style says `"$accent"` and a look is changed in one line. Tokens are in the sRGB hex that designers know (`"#e8c170"`) and converted to the engine's linear colors when the theme is loaded.
- **`styles`**: a map from a **class name** to a style. A class name is a dotted path, `button`, `button.primary`, `panel`, `label`, `label.title`, `slider`, `toggle`, `progress`, `tooltip`, `modal`; a lookup of `button.primary` that finds no such style falls back to `button`, and then to the engine's defaults (what the components carry today).
- **`extends`**: the path of another theme. A theme starts from the styles and tokens of what it extends and replaces what it names, so a high-contrast theme is a few lines on top of the normal one.

A style has the same shape for every widget kind, a set of optional entries, so that one reader serves them all:

```json
{
  "version": 1,
  "font": "assets://fonts/ui.tfont",
  "colors": { "text": "#f2f2f2", "panel": "#1c2030", "accent": "#e8c170" },
  "styles": {
    "button": {
      "sprite": { "path": "assets://ui/button.png", "slice": [6, 6, 6, 6], "unitsPerTexel": 2 },
      "states": {
        "normal":   { "tint": "#bfbfbf", "text": "$text" },
        "hovered":  { "tint": "#ffffff" },
        "pressed":  { "tint": "#808080" },
        "focused":  { "tint": "$accent" },
        "disabled": { "tint": "#595959", "text": "#8c8c8c" }
      }
    },
    "label.title": { "text": "$accent", "size": 28 }
  }
}
```

The entries are `sprite` (a picture, and its nine-slice borders), `states` (a `tint` and a `text` color per state; `on` and `off` for toggles, which use the same state names with `.on` appended), `text` (a color), `size` (UI units per em) and `font`. A state that a style does not name keeps the style's base entry, and a style that names nothing for an entry leaves the component as it is.

### Widgets are given a class

A **`UiStyle { std::string cls; u32 keep; }`** component names the class of a widget (`"button.primary"`). A scene file saves it like any component, so a designer sets a class, not five colors. An entity without one is not touched by the theme. `keep` is a set of flags (`UiStyleKeep::Tint`, `Sprite`, `Text`, `Font`) for the parts a game sets itself; the theme never writes those.

The **current theme** is a resource of every scene, `UiThemeSettings { Asset<UiTheme> theme; }`, set once by the App for all of them (`app.uiTheme() = assets.load<UiTheme>("assets://ui/dark.tuitheme")`), as `AccessibilitySettings` is. A scene that wants another look overrides it in its own resource.

### How a theme reaches the widgets

A system, **`uiThemeSystem`** (PostUpdate, before the widget system), applies a style to an entity **when it needs to**: when the entity gets its `UiStyle`, when its class changes, when the theme changes (a reload, or another theme chosen) and when the player's accessibility settings change. It writes into the components the widgets already read: the five colors of a `UiButton`, `UiToggle::onColor`, a `SpriteRenderer`'s picture and `UiNineSlice`, a `Text`'s color, size and font. No widget, and no part of the renderer, learns about themes, and everything that works today keeps working.

Because it writes when something changes and not every frame, **a game's own edit wins until the next change**: a color set in code after the theme was applied stays, and the next theme change replaces it unless `keep` protects it. This is the same rule `AccessibilitySettings` follows ("applied where the frame is extracted, the game's own values stay") seen from the other side: the theme sets defaults, the game sets exceptions.

The system keeps a version number on the theme and on each styled entity, so a frame with no change visits no entity.

### Accessibility

A theme may carry a **`"highContrast"`** section of the same shape as the theme itself, which is laid over the theme while `AccessibilitySettings::highContrast` is on: the tokens and the styles it names replace the normal ones, so a game ships its own readable look (a black panel, white text, a thick focus ring) instead of relying only on the engine's black or white text. Without that section, a theme gets the engine's own high-contrast look (the text pass of #829 stays as the fallback for texts that no theme styles). Switching the setting is a theme change, so every styled widget follows in the next frame.

The same mechanism serves a colorblind-safe palette: a game offers another `.tuitheme` that extends the normal one with other tokens.

### Built-in theme

The engine ships **`engine://ui/default.tuitheme`** with a plain look that matches today's component defaults, so a game gets a consistent look by assigning it, and the UI examples use it instead of repeating colors. It uses no pictures, only tints, so it needs no art.

## Implementation notes (#592)

The first slice follows the decision, with these differences, each for a reason found while building it:

- The field of `UiStyle` is `styleClass`, not `cls`: the coding standards spell names out.
- `uiThemeSystem` runs in PreUpdate, before the widget system, and not in PostUpdate: the widget system runs in PreUpdate and reads the button colors the theme writes, so the theme has to come first in the same frame.
- The first slice named only a state's `tint`, because a per-state text color needs the widget system to change a label's color with its button's state. A later slice of #592 added it: a state is a `{tint, text}` with either or both (`on` keeps only its `tint`), the widget system colors a `Text` with a `UiTextStates` by the state of the button on it or above it, and the theme writes that component.
- A toggle's "on" is a sixth state (`on`) rather than `.on` appended to every state, because a toggle has one `onColor` that the widget system multiplies with the button's state color.
- A slider and a progress bar get a `fill` entry, because their fill is a color of its own and not a state.
- Not in this slice: `engine://ui/default.tuitheme`, the theme window of the debug UI, and moving the UI examples to a theme. The default theme came in a later slice of #592, built into the engine as text (as the default font is, ADR-0031) rather than shipped as a file, since the engine has no asset folder of its own; the App loads it at start but leaves `App::uiTheme()` empty, so a game is styled only when it chooses a theme. Its panels get a dark tint where the components default to white, so text reads over them.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| CSS-like selectors and cascading (RmlUi, Godot's theme type variations) | A selector engine, specificity and inheritance rules are a language of their own, and every widget kind has a few states, not a document. Class names with one fallback are enough for menus and settings screens and are easy to explain; selectors can be added over the same style data if games outgrow them. |
| A style struct inside every widget component | Same as today: nothing is shared, and a theme would have to be copied into each entity. |
| Applying the theme every frame | Simple to reason about, but it would overwrite a game's own edits (a flashing button, a color that shows damage) and visits every widget every frame for a change that happens once. Applying on change keeps the game's exceptions. |
| Resolving the style at draw time, so components never hold theme colors | Would make the theme the owner of the colors and need every widget system and the extraction to know about it, and would break code that reads `UiButton::normal`. Writing to the components keeps the change small and every existing test valid. |
| Themes as code (a `UiTheme` struct a game fills) | Fine for a small game, but not editable by a designer, not hot reloadable and not something the editor can show. The struct is still what the loader fills in, so code can build one too. |
| Skinning with Dear ImGui styles | ImGui is for the debug UI and the editor (ADR-0013), not the game's UI (ADR-0032). |

## Consequences

**Positive**
- One file changes the look of every widget of a class, and a second file gives the player another look.
- Hot reload works through the asset system: saving the theme changes the UI while the game runs.
- High contrast and colorblind-safe looks become themes a designer writes, which fits #610 better than another engine-side color rule.
- No widget, system or renderer code changes; the new parts are an asset, one component, one resource and one system.

**Negative / costs**
- Two sources for a widget's color (the theme and the game's code) with a rule to learn: the last writer wins, and `keep` protects. A game that edits colors in code every frame never sees a theme on them, which is what it asked for.
- Class names are strings, and a typo falls back to the parent class without an error. The theme debug window (below) lists the classes in use and the ones that matched nothing.
- The state names are fixed by the widget kinds; a new kind of widget adds states to the format.

**Follow-up work**
- `UiTheme`, its loader and the `.tuitheme` format with a version field and clear errors that name the class and the entry (#592 sub-issue).
- `UiStyle`, `UiThemeSettings` and `uiThemeSystem`, with tests for each widget kind and for the "game's edit wins" rule.
- `engine://ui/default.tuitheme` and the UI examples moved to it.
- A **UI theme** window in the debug UI: the classes in use, the ones that matched nothing, and a switch of themes.
- `highContrast` in a theme, and the accessibility guide updated.
- Scene files: `UiStyle` saved and loaded like the other widget components.

## Revisit if

- Games need rules that depend on the place of a widget (the buttons of a modal look different), which selectors answer and class names do not.
- The editor needs to edit a theme with a live preview and finds the format too loose to round-trip.
- Applying on change turns out to miss changes (a component replaced behind the system's back), which would make a per-frame check of versions worth its cost.
