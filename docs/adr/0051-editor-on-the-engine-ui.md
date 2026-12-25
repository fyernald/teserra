# ADR-0051: The editor and the debug tools are built with the engine's own UI, and Dear ImGui leaves the engine

- **Status:** Proposed
- **Date:** 2026-12-25
- **Related:** #129 (the editor), #1022 (the window), [ADR-0013](0013-dear-imgui-debug-ui-and-editor.md) (replaced), [ADR-0032](0032-game-ui.md) (game UI), [ADR-0044](0044-ui-themes.md) (UI themes), [ADR-0031](0031-text-msdf-fonts.md) (text), [ADR-0050](0050-editor-documents-and-undo.md) (documents and undo)

## Context

ADR-0013 chose Dear ImGui for the debug tools and "the future editor", in October, when the engine had no UI of its own. Since then the engine has one (ADR-0032 and what followed): UI elements are entities with anchored rects, laid out by containers, with scrolling, text fields, buttons, toggles, tabs, dropdowns, modals, tooltips, drag and drop, focus for the keyboard and gamepads, MSDF text that stays sharp at any size, and themes that are assets reloaded while the program runs (ADR-0044).

The first editor window (#1022's first two pull requests) was drawn with ImGui. The owner of the project decided that this is the wrong base: the editor should be made with the engine's own UI, and once that UI can carry it, the debug tools too, so that ImGui leaves the engine. The reasons that hold:

- **The look has to follow the design and keep changing.** The editor starts from a mockup that will be polished. ImGui's look is a style struct over a fixed set of shapes; the engine's UI is pictures, nine-slices, fonts and colors from a theme asset, which can match a design and be changed without touching code.
- **One UI to learn and to improve.** A game's developers build their menus with the engine's UI. When the editor uses it too, every widget the editor needs (a tree, a field that is dragged to change a number, panels that split) is there for games, and every fix reaches both.
- **The editor proves the engine.** An editor built on the engine's UI, text and input finds their bugs and their slow parts before games do, as the ImGui renderer once tested the RHI (ADR-0013).
- **Engine first.** Everything the engine's own programs show, the editor and the debug tools alike, is drawn by the engine's own UI, so the engine has one UI and no third-party one beside it.
- **Fewer dependencies.** Neither the editor nor a game's debug build would need ImGui or its docking branch.

What the engine's UI lacks for an editor: panels that split the window and can be resized, a tree whose rows open and close, rows of fields that edit numbers, vectors, colors and references, menus with shortcuts, a picture of the scene drawn into a part of the window, and keyboard shortcuts that do not go through ImGui.

## Decision

**The editor's window is a scene of UI entities drawn by the engine, and `teserra_editor` does not use ImGui.**

- The window is its own `scene::Scene` (the *editor scene*), the App's active scene while the editor runs. Its entities are the menu bar, toolbars, panels and their rows; the scene being edited is another scene, which the editor scene never contains. The edited scene is drawn into a texture that the viewport panel shows (the App's game view of #1020, extended to name the scene it draws).
- **Panels are retained, not redrawn.** A panel builds its entities once and updates them when the document changes (a revision number that every edit, undo and redo moves on), not every frame: the outliner adds, removes and renames rows; the inspector rebuilds its rows when the selection changes and updates the values of its fields otherwise. A click on a widget becomes an edit of the document, as before, so undo stays as ADR-0050 has it.
- **The look comes from a theme asset** (ADR-0044), `editor://themes/dark.tuitheme`, with the editor's classes (panel, tab, row, field, button, toolbar button, menu). Its colors and metrics are those of the mockup, and changing them means editing the asset, while the editor runs. The `editor::Theme` struct of the first pull request is replaced by it.
- **The missing parts are added to the engine's UI, for games too**, each tested without a GPU like the rest of the UI:
  - `UiSplitter`: a bar between two panes of a row or a column that the mouse drags to share the room between them.
  - **Docking** (`UiDock`): the editor's layout is a tree of splits whose leaves are dock areas, each holding one or more panels as tabs. Dragging a panel's tab onto another area's tabs puts it there as a tab; dropping it on an edge of an area splits that area and puts the panel beside it; dragging the last panel out of an area removes the area and gives its room to its neighbor. So the inspector can go from the right to the left, and several panels can share one area as tabs. The layout is data (the tree, the shares of the splits, the tabs and which is open), saved with the editor's settings and loaded back, with a reset to the design's layout. Panels stay inside the main window; windows of their own come later if needed.
  - `UiTree`: rows with indentation, an arrow that opens and closes a row's children, selection with Ctrl and Shift, and drag and drop between rows (the outliner's reparenting), on top of `UiScroll` and `UiDraggable`.
  - `UiNumberField`: a number that the mouse drags or the keyboard types, with a step and limits, which vector and color fields are rows of; a field of a reference is a dropdown.
  - `UiMenuBar` and menus, from dropdowns, which show each action's shortcut.
  - A picture of a render target on a UI rect, so the viewport shows the scene and later the game.
- **Commands stay actions.** `editor::Actions` keeps its ids, labels, icons and enabled and checked states; a shortcut becomes a `platform::Key` with modifiers, read from the App's input, so no ImGui key remains.
- **What has no UI in it stays as it is**: the document, the history and the edits (ADR-0050), the scene files and the autosave, the math of the view's camera and its tools (picking, boxes, handles, drags with snapping), and the rows that the outliner shows. Only the drawing and the clicks are written again.
- **The debug tools move to the engine's UI too, and ImGui leaves the engine, last.** It is not urgent: the editor comes first, and the games and examples keep their ImGui debug tools until then. Once the editor is done, the debug tools (the stats overlay, the profiler window, the log console, the entity inspector) are rebuilt on the engine's UI, sharing the editor's panels where they are the same (the console, the inspector). A game writes its own debug windows with the engine's UI. `teserra_debug_ui`, its ImGui renderer pass and the ImGui dependency are then removed, with `TESERRA_WITH_DEBUG_UI` kept as the switch that leaves the debug tools out of a game. Until then the debug tools stay on ImGui, and nothing new is built on it. ADR-0013 is replaced in full.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **Keep ImGui for the editor** (ADR-0013) | Quickest, and the first window already works, but the owner ruled it out, and its look cannot follow the design as far as the engine's UI can. |
| **Keep ImGui for the debug tools only** | Less work now, but two UI systems in the engine for good, and a game's developers would learn both. |
| **A separate immediate-mode UI of the engine's own, for tools** | A second UI system next to the game UI, with its own text, input and themes to keep up, and nothing of it shared with games. |
| **Qt, or a web view** | A large dependency and another way of building UI, far from the engine; the editor would no longer show the engine's own rendering in its panels. |
| **Fixed splits with tabs, docking later** | Less work at first, but the owner wants panels moved anywhere and tabs merged from the start, and a fixed layout would be rewritten when docking came. |
| **Floating windows of their own from the start** | Windows outside the main window need the platform to make more windows and the renderer to draw into them; docking inside the main window covers what the editor needs now. |

## Consequences

**Positive**
- The editor looks like its design and can be restyled by editing a theme, while it runs.
- Games get splits, trees, number fields and menus.
- One UI in the engine: the editor, the debug tools and games are built the same way, and ImGui is no longer a dependency.
- The editor tests the UI, text and input of the engine every time it is used.

**Negative / costs**
- Docking is the largest of the new widgets, and the one most likely to have bugs: every move of a panel is tested (to a tab, to each edge, out of the last tab, and the layout saved and loaded back).
- More work before the editor is usable than with ImGui: the missing widgets come first. The debug tools are rebuilt too, and a game that wrote its own ImGui debug windows moves them to the engine's UI (a breaking change, noted when ImGui is removed).
- The first two window pull requests of #1022 are redone (their drawing), and their parts without UI are kept.
- An editor with thousands of rows asks more of the UI's layout than games have so far (about 0.17 ms for 1,000 rects today). The outliner and the inspector make rows only for what is shown, if it shows.
- Text input in the engine's UI has to be as good as a tool's: selection, copy and paste, undo of typing. Gaps found there are fixed in the UI.

**Follow-up work**
- The UI widgets above, one pull request each with tests and docs, before the panels that need them.
- #1022 again on them: the window, the outliner, the inspector, the viewport with its tools, the console and the file dialogs.
- The App's game view names the scene it draws, so the editor scene is active while the edited scene is drawn into the viewport.
- Last, after the editor: the debug tools on the engine's UI, then the removal of `teserra_debug_ui` and ImGui (#1040).

## Revisit if

- The engine's UI cannot keep up with the editor's panels in speed after the rows that are not shown are left out.
- The editor needs windows outside the main window (a second monitor), which the engine's UI does not draw.
