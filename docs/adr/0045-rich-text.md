# ADR-0045: Rich text, a bracket markup parsed into runs that the layout and the extraction share

- **Status:** Accepted (all four slices are in, #923, #936, #954, #959 and #963)
- **Date:** 2026-12-19
- **Related:** #592 (game UI containers, text input and themes), [ADR-0031 text and MSDF fonts](0031-text-msdf-fonts.md), [ADR-0032 game UI](0032-game-ui.md), [ADR-0044 UI themes](0044-ui-themes.md), [renderer.md](../architecture/renderer.md#text), [ecs.md](../architecture/ecs.md#dialogue)

## Context

A `Text` has one color, one size and one font. Dialogue, item descriptions, tutorials and tooltips want more: a word in the color of a rare item, a name in bold, a shaking "NO!", an icon of a key in the middle of a sentence ("Press [E] to open"). #592 lists "rich text: bold, color, images and effects in `Text`, with wrapping and alignment" and leaves the markup as a decision.

What exists:

- `renderer::layoutText()` turns UTF-8 and a font (or a chain of fonts, #690) into `PositionedGlyph`s: a quad, an atlas rect, a line and the font of the chain that drew it. It keeps no link from a glyph back to the text it came from.
- `scene::Text` is one string with one `color`, `size` and `font`. Extraction (`extractTexts()` for world text, the UI branch of `extractUi()` for UI text) lays the string out and pushes one sprite per glyph, all with `text.color`.
- `TypedText` (the dialogue box, #682) reveals a string a few characters at a time through `visibleText()`, and writes the visible part into `Text::text`.
- The accessibility rules read text colors (#771 contrast check, #829 high contrast) from `Text::color`.
- Brackets are common in game text: the engine's own captions are written `[Elder] Welcome.` (`formatCaption()`), and translators write `[Name]` placeholders.

What the solution must do:

- Let one string carry spans with their own color, size, font weight and effects, and inline images, wrapped and aligned as one block.
- Not change any existing text: a string with brackets that never asked for markup draws as it does today.
- Work with `TypedText` (a half-revealed tagged string must not show a tag), with the contrast and high-contrast rules, and with the font fallback chain.
- Allocate nothing in a steady state, like the layout does.
- Be a format a translator can read and a tool can check.

## Decision (proposed)

### Opt-in markup in `Text`

`Text` gets **`bool markup = false`** (and a scene file field of the same name). With it off nothing changes, so no existing string is read as tags. With it on, the string is parsed as the markup below at layout time. Dialogue and tooltips switch it on; captions keep it off.

### The markup

Tags are in square brackets, closed in the reverse order they were opened:

| Tag | Effect | Slice |
|---|---|---|
| `[color=#rrggbb]`, `[color=#rrggbbaa]`, `[color=name]` ... `[/color]` | the glyphs are tinted by this color (multiplied with `Text::color`) | 1 |
| `[b]`, `[i]` ... `[/b]`, `[/i]` | the span uses the font's bold or italic variant | 2 |
| `[size=1.5]` ... `[/size]` | the span is this many times as large | 2 |
| `[wave]`, `[shake]`, `[rainbow]` ... `[/wave]` | the glyphs move or change color with time | 3 |
| `[img=coin]` | an image in the line, by its name in the `TextImages` component; nothing closes it | 4 |
| `[url=id]` ... `[/url]` | the span is a link: a click sends a `UiLinkClicked` event with the id | 4 |

- **Escaping.** `[[` is a literal `[`. A `]` alone is a literal `]`. A tag that is not known, or a name or value that does not parse, is **shown as written** (so a typo is visible) and logged once per string. A tag left open at the end closes there.
- **Color names** are a short fixed list (`white`, `black`, `red`, `green`, `blue`, `yellow`, `orange`, `gray`, ...), and also the names of a theme's tokens (`[color=$accent]`, ADR-0044), which is how a text follows a theme or a high-contrast switch.
- The form is the BBCode that Godot uses, which writers know, and it keeps `<` and `>` free for the game's own formatting and HTML-like tools.

### Parsing into runs

`scene::parseMarkup(std::string_view source, MarkupResult& out)` (in the scene module, no GPU) gives a **plain string** with the tags removed and a list of **runs**: `{ u32 begin, end; (byte range of the plain string) Color color; f32 size; u8 style (bold, italic); u8 effect; u32 link; }`. The parse reuses the memory of `out`, allocates nothing once warmed up, and is the only place that knows the syntax. It is the function that a tool can call to check a translation's markup (`teserra_langcheck` can report a tag left open or a count of tags that differs from the source language).

### Layout and extraction

**Slice 1, color and escaping, changes no metric.** The layout runs on the plain string exactly as it does today, so wrapping and alignment are untouched. `PositionedGlyph` gets **`u32 source`**, the byte offset of its code point in the plain string; extraction finds the run of a glyph by walking the runs in step with the glyphs (both are in text order), and multiplies `text.color` by the run's color. `measureText()` and every existing caller stay as they are.

**Slice 2, size and weight, changes metrics.** A run with another size or font style changes a glyph's advance and a line's height, so the layout takes the runs: `layoutText(fonts, plain, options, runs, out)` scales the advance and quad of a glyph by its run's size, picks its font by the run's style (the first font of the chain's bold or italic variant: `Font::setVariants({.bold, .italic})`, falling back to the regular font when a variant is missing, not to a synthetic slant), and sets a line's height to its tallest run's. Kerning applies between glyphs of the same font and size only. The overload without runs is the same code with none. A nested size is of the text, not of the tag around it, as with colors: the innermost one counts. A text that is bold and italic takes the bold variant, then the italic one, when there is no bold italic font.

**Slice 3, effects**, are applied at extraction, from the run's `effect`, the glyph's index in the text and the scene's time: an offset or a color per glyph, never a change of layout, so they cost one extra pass over glyphs of runs that have an effect. `AccessibilitySettings::shake` scales their motion, and reduced motion removes it (they are the engine's own effects; ADR-0037's flash limit applies to color effects, which cycle slower than three times a second).

**Slice 4, images and links.** An inline image is one character of the plain string (U+FFFC) with a run of its own, whose `TextRun::box` gives the layout its size and its place on the baseline; it advances and wraps like a letter and is drawn with its own texture (another batch item). The tag has a name and not a path, as first proposed: `TextImages` on the entity gives the name its texture and region, so no translation holds a file path, and a game swaps the icons of a keyboard for those of a gamepad without touching the text. A link is clickable in a UI text whose element has a `UiLinks` component: `uiLinkSystem` lays out the text under the pointer and finds the link there, so nothing is kept for the texts that are not pointed at.

### Interaction with the rest

- **`TypedText`** reveals the **plain** text: it types over the source and steps over whole tags, which take no time, and the runs apply to the part shown, so a tag is never visible while it types and a color does not start late.
- **Accessibility.** The contrast check and high contrast read a text's `color`; a run with its own color is measured and replaced the same way, run by run (slice 1 follow-up), so `[color=red]` on a red panel is found, and with high contrast on, runs lose their colors in favor of black or white.
- **Fonts.** A chain still supplies the glyphs; weight and slant are the variants of the first font only, and the fallback fonts draw what the first lacks in their regular style.
- **Localization.** `Localizer` strings carry the markup unchanged; `{name}` placeholders and tags do not clash since one uses braces and the other brackets.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| HTML-like tags (`<b>`, `<color=red>`), as Unity does | `<` and `>` appear in game text and in the formatting of other tools; brackets collide with captions and `[Name]`, but those are solved by the opt-in flag and `[[`. |
| Markup always on | Breaks every string with brackets today, including the engine's own captions. |
| A span list in code (`Text::spans`), no markup | Right for generated text and the format the parser produces, but translators and writers need text in one string, and dialogue files hold one string per line. The parser's output is that list, so code can also build it. |
| Laying out each span as its own `Text` | Wrapping and alignment would not flow across spans, and a word that changes color in the middle would break. |
| Synthesizing bold and italic (outline thickening, a shear) | Looks wrong on MSDF fonts at small sizes and fights hinting-free art; real variants are what type designers make. A game with no variant font shows regular text, which is honest. |
| Complex script shaping together with rich text | A separate decision (#592 lists it, ADR-0031 excludes shaping); the run list is compatible with a shaping step later, since runs carry byte ranges. |

## Consequences

**Positive**
- Colored words and escaped brackets arrive first, in a small change that touches no metric and no existing text.
- One parser serves the layout, the typewriter, the contrast check and the language checker.
- No new dependency, and a steady state allocates nothing.

**Negative / costs**
- `PositionedGlyph` grows by a `u32`, and the layout API gains an overload (slice 2).
- A second source of text color: `Text::color` and runs. The accessibility rules have to look at runs, or text in a run escapes the high-contrast rule (slice 1 follow-up).
- The markup is a language: an unknown tag shows as written, which is visible but not an error the engine refuses. `teserra_langcheck` checks translations against the reference language (#956): by which tags they have, not how many, since word order differs.

**Follow-up work**
- Slice 1 (a sub-issue of #592): `Text::markup`, `parseMarkup()`, `PositionedGlyph::source`, the run tint in both extraction paths, tests and the `Text` docs; scene file field.
- Slice 2: layout with runs, font variants (`.tfont` links or `Font::setVariants()`), `[size]`, `[b]`, `[i]`.
- Slice 3: effects. Slice 4: inline images and links.
- `TypedText` on the plain text; the contrast check and high contrast by run; `teserra_langcheck` markup checks.

## Revisit if

- Writers need nested rules the tag list cannot say (a style that applies to a named kind of word everywhere), which a theme's text styles could answer.
- A shaping library is chosen for complex scripts; the layout then needs the runs before shaping, not after.
- Effects need per-glyph state (a letter that falls and stays), which would make them a component and not a pure function of time.
