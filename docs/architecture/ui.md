# Game UI

The HUDs, menus and cards of a game (#431, decided in [ADR-0032](../adr/0032-game-ui.md)). Dear ImGui stays the debug UI ([ADR-0013](../adr/0013-dear-imgui-debug-ui-and-editor.md)).

## Elements and layout

A UI element is an entity with a `scene::UiRect` (`<teserra/scene/ui.hpp>`). Its parent rect is that of the nearest ancestor (`Parent`) with a `UiRect`, or the screen.

- **UI space** has its origin at the bottom-left and +Y up, like the world. One unit is a pixel at `UiSettings::referenceHeight` (720): the scale is output height / reference height, rounded down to a whole number with `integerScale` for pixel art. The width follows the window's aspect.
- **Anchors** (`anchorMin`, `anchorMax`, 0 to 1 of the parent) fix the corners; `size` is added to the anchored span, so point anchors give a fixed size and `UiRect::filled()` stretches. `pivot` is the point `position` places. `UiRect::anchored(anchor, position, size)` covers the common case of a corner or an edge.
- **Visual transform:** an entity's `Transform`, if any, moves, scales and turns the laid-out rect around its pivot, with its children. Tweens animate UI through it without changing the layout.
- **Layout** (`teserra.ui_layout`, PostUpdate) resolves parents before children into a `UiResolved` (rect, visual matrix, clip, layer, depth). A new element gets its `UiResolved` at the sync point, so it shows from the same frame's render.

## Drawing

Render extraction puts UI items in `FramePacket::uiSprites` with a `uiView` in UI units, and the renderer's `UiPass` (an overlay pass the App adds) draws them **after** the composite pass into the output at the output's resolution. Camera shake, zoom and a fixed-resolution scene target never affect the UI.

- A `SpriteRenderer` on a UI element **fills its rect** (its `size`, `pivot` and `layer` are not used); tint, flash, UVs, blend and material work as in the world.
- A `Text` is laid out inside the rect: its `pivot` (top-left origin, as for world text) maps that point of the text block onto the same point of the rect. `size` is in UI units. A `UiTextPadding {padding}` (left, bottom, right, top, as a container's) keeps room free inside the rect, so the words of a field start in from its edge; it is saved in scene files.
- **Order:** the rect's `layer` (children add theirs to their parent's), then depth in the hierarchy, then text over images. Siblings at one depth that overlap should use different layers.
- **Clipping** (`clipChildren`) cuts axis-aligned quads on the CPU, so batches need no scissor state; rotated children are left whole.

## Input

The App fills the `UiScreen` resource (output and window sizes, mouse position). `teserra.ui_pointer` (PreUpdate, from last frame's layout) sets `UiPointer`: the mouse in UI units, the topmost visible rect with `blocksInput` under it (by layer, then depth), and `overUi`, which tells the game to ignore the click. `uiHitTest(world, point)` is the same test.

## Widgets

`<teserra/scene/ui_widgets.hpp>` (#432). Images are `SpriteRenderer`s and labels are `Text`s; the rest are components next to them.

| Component | What it does |
|---|---|
| `UiNineSlice` | Draws the sprite as nine pieces, so borders (in texels, from a sheet region's `"border"` with `uiNineSliceOf()`) keep their size at any rect size |
| `UiButton` | States normal, hovered, pressed, focused, disabled, shown as the sprite's tint; a click (press and release on it) or confirm while focused sends `UiClicked` once, whose `count` is 2 for a double click (the mouse clicking it again within `UiSettings::doubleClickSeconds`, 0.4 s of real time, by default) and 1 otherwise. Buttons take the mouse without `blocksInput` |
| `UiSlider` | With a `UiButton`: a 0 to 1 value dragged with the mouse or stepped with left and right while focused; sends `UiValueChanged` |
| `UiProgressBar` | A fill over the sprite, left, right or up, and a trail that holds and then eases down after the value drops (lost health) |
| `UiNumberField` | With a `UiButton` and a `UiTextInput`: a number dragged sideways with the mouse or typed, kept within limits and rounded to a step; sends `UiValueChanged` ([ecs.md](ecs.md#ui-containers)) |
| `UiSplitter` | With a `UiButton`, between two panes of a row or a column: shares the room between them by a fraction that dragging the bar changes, each pane kept at a smallest size ([ecs.md](ecs.md#ui-containers)) |

**Focus:** `UiFocus` is the button the keyboard and gamepad act on. Arrows, the d-pad and the left stick (once per push) move it to the nearest button in that direction (straight ahead counts less than sideways); the first press focuses the top-left one. The mouse takes the focus when it enters a button, or only when it presses one with `UiSettings::focusOnPress`, as a tool wants. Enter or the gamepad's South confirms. The App fills these from input into `UiScreen`; `teserra.ui_widgets` (PreUpdate) applies them.

## Docking

`<teserra/scene/ui_dock.hpp>` (#1038, [ADR-0051](../adr/0051-editor-on-the-engine-ui.md)): how a window's panels share it, as the editor's do. A `DockLayout` is a tree: a split shares its room between two children, side by side or one above the other, by a fraction; a leaf is an area that holds panels as tabs, one of them shown. Panels are named by ids the program chooses.

- **Moving a panel:** `dockTab(panel, area, index)` puts it in an area's tabs (or along its own) and shows it; `dockBeside(panel, area, side, fraction)` splits the area and puts a new area with the panel on that side, taking `fraction` of the room. So the inspector goes from the right to the left, and several panels share one area as tabs.
- **Areas come and go with their panels:** an area that loses its last panel goes, and the other child of its split takes the split's place, so no split is left with one child. The root area alone may be empty. A panel never goes beside itself, and a move that cannot be done changes nothing.
- **Saved as text:** `write()` gives JSON (`{"version": 1, "root": {...}}`, an area as `{"panels": [...], "active": 0}`, a split as `{"split": "horizontal", "fraction": 0.2, "first": ..., "second": ...}`), and `read()` reads it back. A broken file is refused with `InvalidData` naming where (deeper than 64 levels included), and an untidy one is tidied: a panel written twice keeps its first place, empty areas go, a fraction is kept between 0 and 1, an active tab out of range shows the first. `keepOnly(known, fallback)` fits a saved layout to the panels a program has now: unknown ones go, new ones join the tabs of `fallback`'s area.
- **No entities:** the layout is plain data, tested on its own, a thousand random moves included; the UI's dock builds rects, splitters and tabs from it.

A **`UiDock`** on a rect puts a layout on the screen. Each panel is an entity with a `UiRect` and a `UiDockPanel {id, title}`, made by the program; `uiDockSystem` (PreUpdate, after the drag and splitter systems) does the rest:

- **Pieces:** when `revision` differs from what it built, it makes a container for each split with a `UiSplitter` bar between its children (`UiDockBar`), and for each area a row of tabs over a content rect. The panels of the area become children of the content rect, filled, and only the shown one is visible. Every piece has a theme class (`dock.split`, `dock.bar`, `dock.area`, `dock.tabs`, `dock.tab`, `dock.tab.mark`, `dock.content`, `dock.zone`, `dock.ghost`), so the look is the theme's. `dock.tab.mark` is a line `markHeight` thick along the top of each tab, a `UiToggleMark` of it, so it shows on the shown tab only. With `UiDock::closableTabs`, each tab also has a button at its right end (`dock.tab.close`, showing `closeText`, a `UiDockClose`) that takes its panel out of the layout, as a change sent with `UiDockChanged`; the panel is hidden, alive, until the program docks it again. A panel the new layout leaves out is let go of, alive and out of the dock.
- **Tabs:** a tab is a button (`UiDockTab`) whose click shows its panel, and a `UiDraggable` of kind `kUiDockTabKind`. Dropped on another area's row of tabs or in the middle of an area, it joins those tabs; dropped in the band along an edge of an area (`edgeShare` of it, `UiDockZone`), it splits the area there and takes `dropShare` of it. The bands show only while a tab of the dock is dragged, and a ghost with the tab's title follows the mouse. A drop anywhere else changes nothing.
- **Splitters:** the layout follows a splitter while it is dragged.
- **Saving:** `UiDockChanged` is sent when the player moved or showed a tab or let go of a splitter, which is when a program writes `layout` to its settings. A dock is not saved in scene files: its program builds it.
- **Order:** a container places its children in the order of their `Children`, so the dock gives its pieces their `Children` in the order it made them.
| `UiTree` | On a column of `UiTreeRow`s: indents them by depth, opens and closes them by their arrows, selects with Control and Shift, and reports rows dropped before, into or after others ([ecs.md](ecs.md#ui-containers)) |
| `UiMenu` | A title, on a menu bar or of its own, or a context menu opened by a right press (`UiContextMenu`), whose `UiMenuItem`s send `UiMenuChosen` ([ecs.md](ecs.md#ui-containers)) |


## Performance

Layout of 1,000 nested rects (100 chains of 10, with clips) takes about 0.17 ms a frame in Release on the reference machine (`teserra_scene_bench "[ui]"`), without allocating after the first frames. A frame of 200 widgets, their systems and extraction takes about 0.06 ms.
