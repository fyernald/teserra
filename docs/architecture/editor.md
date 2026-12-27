# Editor

The editor is the `teserra_editor` library (layer 8, above the engine) and the programs built on it. This page grows with the editor (#129); the decisions are in [ADR-0050](../adr/0050-editor-documents-and-undo.md), and the plan before it in [editor and scripting (future)](editor-and-scripting-future.md).

Two parts: a document of a scene, its history, the edits every editor offers (#1021) and playing the scene (#1024), which need no window; and the window (#1022), which draws a document and turns clicks into edits. Both run in tests without a window or a GPU: the window's tests build it in a scene of their own and use it with the mouse and the keyboard, as a person does.

## Documents

An `editor::Document` is one scene being edited: a `scene::Scene` that the caller makes, the `SceneSchema` it is read and written with, the path of its file, the history of its edits and the selection. The scene can be one of the App's (`App::scenes()`), so the editor's window shows it in a game view.

```cpp
scene::Scene& edited = app.scenes().create("Edited");
editor::Document document(edited, schema);
document.open(text, "assets://levels/cave.tscene");   // the text of the file
// ... edits ...
if (document.modified()) {
    const Result<std::string> saved = document.save();  // the text to write
    // write it to document.path(), then:
    document.markSaved();
}
```

- The document does not read or write files: the caller does, so saving can fail without the document believing it is saved.
- `modified()` is true while the history is not where it was at the last save. Undoing back to the save makes the document clean again.
- While a scene is edited, the systems that run on it should only show it (#1026). [Play](#play) runs a copy.

## Selection

The selection is a list of stable ids (`StableId`, the ids of the scene file), in the order the entities were selected, not entity handles. An undo that makes an entity again makes it with the same id, so it is still selected. `selectedEntities()` gives the entities that exist, `select()` takes ids or entities, and selecting is not an edit: undo does not go back over it.

## Undo

Every change goes through `Document::change()`, with the entities it touches:

```cpp
const ecs::Entity touched[] = {crate};
document.change("Move", touched, [&](ecs::World& world) -> Result<void> {
    world.get<scene::Transform>(crate).position.x += 1.0F;
    return {};
}, editor::ChangeOptions{.mergeKey = dragId});
```

- Before the change runs, the document writes the touched entities as text (`scene::writeEntities()`, [ecs.md](ecs.md#some-entities-of-a-scene)); afterwards it writes them again with the entities the change made, which it finds by their new stable ids. The history keeps the two texts, the ids made and destroyed, and the selection before and after.
- **Undo** destroys what the edit made and reads the text from before onto the world (`scene::updateEntities()`, which makes destroyed entities again with their ids). **Redo** destroys what it destroyed and reads the text from after.
- So no edit has undo code of its own, and a game's components undo like the engine's. The one rule: `touched` names every entity the change changes or destroys. A change that destroys an entity it did not name fails an assertion.
- A change that fails returns its error and is not recorded; it must leave the world as it was.
- **Gestures.** Changes with the same `mergeKey` are one step while the gesture is open: a drag of a hundred mouse moves undoes in one go. `closeGesture()`, when the mouse is let go, or any other edit, undo or redo ends it. A change that joins the open gesture touches the same entities and makes and destroys none (asserted), so the document writes no text for it: the text from before is the gesture's first, and the text from after is written once, when the gesture ends (`Edit::afterPending`). A stroke on a large tilemap then costs only the painting at each mouse move (#1056).
- **What a step keeps.** Once a step is done (and its gesture ended), the history keeps only the part of its two texts that differs, with the length of the start and the end they share (`Edit::trimmed`, `sharedHead`, `sharedTail`). Undo writes the entities as the step left them and puts the part from before in place of the part from after; redo does the other way round. If the entities were changed outside the history in that part, the undo fails with an error rather than guess. A brush stroke on a map of a million tiles keeps a few lines of tiles instead of the map twice (`History::keptCharacters()`).
- The history keeps the last 256 edits (`DocumentOptions::historyLimit`).
- **Files** ([ADR-0053](../adr/0053-edits-of-files-in-the-history.md)). An editor that changes a file of the project rather than the scene, such as the [timeline](#timeline) a clip or the [tileset editor](#tiles) a tileset, calls `Document::changeFile(label, path, text, mergeKey)`: the document writes the file through `DocumentOptions::files` (the App's mounts), loads its asset again, and keeps the file's text before and after as a step of the same history, which undo and redo write back. The file must exist; a document without files edits none.

## Edits

`<teserra/editor/edits.hpp>` has the edits of every editor, each one step of the history:

| Edit | What it does |
|---|---|
| `createEntity()` | An entity with a `Name` and a `Transform`, below a parent if given, selected |
| `deleteEntities()` | Destroys entities with everything below them; the entities that refer to them are touched too, so undo points a camera back at the door it followed |
| `copyEntities()`, `pasteEntities()` | Copy writes the trees as text, which a paste reads as new entities with ids of their own, in the same document or another; the copies are selected |
| `duplicateEntities()` | A copy pasted next to the originals |
| `setParent()` | Moves entities below another or to the top; refuses to put an entity below itself |
| `rename()` | Sets or takes off the `Name` |
| `addComponent()`, `removeComponent()` | A component of the schema by its name |

`<teserra/editor/tile_edits.hpp>` has the edits of a tilemap tool (#1033), for the layer of a map that a `TileTarget` names and with a `scene::TileBrush`, which is a tile, a [terrain](renderer.md#terrains) or, empty, an eraser:

| Edit | What it does |
|---|---|
| `addTileLayer()` | An empty layer on top of the others |
| `paintTiles()` | The cells on the line between two positions of the mouse; with one gesture, a whole stroke is one step |
| `paintTileRect()` | Every cell of a rectangle |
| `fillTiles()` | The connected area that holds the same tile or the same terrain, up to a rectangle such as the cells in view |
| `paintLayout()` | An area made from rules and a seed ([generated maps](renderer.md#generated-maps)), each kind of ground with its own brush |

- A terrain picks each tile from its neighbors, as `paintTerrain()` does in code. With the tileset's terrains in `TileTarget::terrains`, a terrain that is painted over or erased closes its edges as well, and a fill takes an area of it as a whole although its tiles differ.
- An edit that changes no tile is no step of the history.
- An edit writes the whole map twice, as every edit writes what it touches. One move of the mouse in a stroke takes about 3 ms on a map of 256 x 256 tiles and 10 ms on one of 512 x 512 (Release, one layer), so split larger levels into several maps (#1056 is to make this cheaper).

A tool's own edit is a `change()` of the same kind. Editing one field through the field tables comes with the inspector (#1026).

## Play

An `editor::PlaySession` (#1024) plays the scene of a document in the editor. It runs a copy, so the document, its history and its selection stay what they were whatever the game does:

```cpp
editor::PlaySession session(document, addGameSystems);   // void addGameSystems(scene::Scene&)

// In the App's update callback, once per frame:
session.update();
app.setGameView({.size = pixels,
                 .shownAt = viewport,
                 .input = session.running(),
                 .scene = &session.shown().scene(),
                 .running = session.running(),
                 .singleStep = session.stepping()});
```

- **`play()`** writes the document as text, as a save does but not to a file, and reads it into a new scene, so unsaved edits play too. The function given to the session adds the systems, events and resources of the game to that scene first, for each play; without one, only the engine's systems run. Its Startup systems run in the first frame.
- **`pause()`** holds the copy, and `play()` goes on with it. **`step()`** runs one frame and holds it again. The frame of a step takes one fixed step (`GameView::singleStep`) however fast the window draws, so each one moves the physics.
- **`stop()`** empties the copy, which stops its sounds, and throws it away. The App may still be in a frame with that scene, so the session destroys it an `update()` later.
- **`shown()`** is the document that panels show: the copy while it plays or is paused, and the edited one otherwise. The copy has the same stable ids and starts with the same selection, so the hierarchy and the inspector work on the running game. Edits made there have a history of their own and are lost with the copy.
- **`setSpeed()`** sets how fast the game runs, from 0.1 to 4 times real time: the time scale of the copy (`scene::Time::timeScale()`), kept for the next plays. The document's scene and the editor's window keep real time. The toolbar's steps are `slowerSpeed()` and `fasterSpeed()` (0.1, 0.25, 0.5, 1, 2, 3 and 4 times).
- What a game keeps outside the scene, such as files it saves or statics, is not copied.
- Play is quick because nothing is built or written to disk: a test plays a scene of a thousand entities, larger than the examples, to its first frame in under a second.

The window has one (`EditorWindow::playSession()`), made in `build()` with `WindowOptions::play`, the function that adds a game's systems to each copy. Play, Pause, Step one frame and Stop are actions (`play.*`, on Ctrl+P, Ctrl+Shift+P and Ctrl+Alt+P) at the right end of the main toolbar, then Slower, the speed and Faster (Ctrl+Alt+-, Ctrl+Alt+0 and Ctrl+Alt+=): the speed's button shows it, "0.5x", and a click on it puts it back to 1x. While the copy plays or is paused, `EditorWindow::shownDocument()` is the copy: the outliner, the inspector, the viewport and the edit actions work on it, the viewport runs it with the keys and the mouse (through the editor's camera), a green frame goes around the view and a bar over it says "Playing. Changes are discarded when you stop." (or Paused), and New and Open wait until it stops. The Game tab shows it through its own cameras ([Game](#game)).

## A game's own editor

The editor is a library so that a game can build its own editor with its components and systems compiled in ([ADR-0050](../adr/0050-editor-documents-and-undo.md)): the editor program gets the game's `SceneSchema` entries and the function that adds its systems, and the engine ships one built the same way with the engine's components only. A game never links the editor. This comes with the window and projects (#1022, #1025).

## The window

`editor::EditorWindow` is the window of the editor, drawn with the engine's own UI ([ADR-0051](../adr/0051-editor-on-the-engine-ui.md)): a scene of its own, apart from the scene being edited, filled with the UI's widgets. A menu bar, toolbars and a status bar go around a dock (`UiDock`, [ecs.md](ecs.md#ui-containers)) of panels.

```cpp
scene::Scene& windowScene = app.scenes().create("Editor");    // the window
scene::Scene& edited = app.scenes().create("Edited");         // what it edits
editor::EditorWindow window;
editor::addStandardActions(window, document);
editor::addStandardPanels(window);
window.build(windowScene, document, {.white = renderer::whiteTexture(app.assets(), app.device()),
                                     .theme = editor::loadEditorTheme(app.assets())});
app.run(windowScene, {.update = [&](engine::App& running, f32) {
    window.update(document, running.windowInput(), &running);
}});
```

`build()` makes the window's entities once; `update()`, each frame after the window scene's PreUpdate, acts on what the user did (the items and buttons pressed, the shortcuts, which do nothing while a text field has the keyboard), greys out what cannot run and updates the panels. The window's UI is one unit to a point of the window, so it shows more as the window grows instead of growing with it, and a widget takes the keys only when it is clicked (`UiSettings::focusOnPress`).

The look will change as the design is polished, so the window keeps what it shows apart from how it shows it:

- **The look** is a UI theme ([ADR-0044](../adr/0044-ui-themes.md)): every rect of the window carries a `UiStyle` of one of the classes in `editor::styles` (`editor.panel`, `editor.button`, `editor.menu.item` and the rest, and the dock's `dock.*`), so its colors and text come from the theme, never from the panels. `loadEditorTheme()` gives the built-in dark theme of the first design (its grays, fields darker than the panels, an orange accent), kept at `editor://themes/dark.tuitheme`, in which what is on, a shown tab, the selected row, the active tool, shows the theme's color for it (`"replace": true`), a ticked box keeps its dark box and shows a check in the accent color (a `UiToggleMark`), and the viewport's picture is untinted (`editor.view`); an editor that wants another look gives the window another theme (`WindowOptions::theme`), which can extend that path, and a theme file is reloaded while the editor runs. The window's scene keeps that theme (`UiThemeSettings::keep`) while the App gives the edited scene the game's. The sizes the layout needs and a theme does not hold (font size, the heights of the bars and rows, the width of the inspector's labels) are `EditorMetrics`. Its text is Roboto and its icons are Lucide's, both compiled into the editor (`loadEditorAssets()`, which also makes the rounded rectangle that buttons, fields, rows, tabs and panels are nine-sliced from; call it before `loadEditorTheme()`). An icon is an `Icon`: `iconText()` gives its glyph, drawn in `editor.icon` or on an `editor.button.icon`, and only the icons the enum names are compiled into the atlas (`engine/editor/CMakeLists.txt`). The panels sit apart, with the window's color between them.
- **Actions** are the commands (`Actions`, `Action {id, label, icon, shortcut, run, enabled, checked, text}`; `text` is what a toolbar button shows of a value that changes, such as the game's speed): undo, delete, a new entity. Menus (`Menu`) and toolbars (`Toolbar`) are lists of action ids, so a command is written once and can be put in a menu, on a toolbar and on a key; a game's editor adds its own. A toolbar puts the ids after `"|"` at its right end.
- **Tabs** show a line in the accent color on the shown one and an x that closes its panel; Window > the panel's name brings it back, shown, into the tabs of a panel of its place in the default layout (`EditorWindow::showPanel()`).
- **The toolbars** are the two rows of the design: the first holds the commands as icons, each with its label as a tip (file, undo and redo, the viewport's tools, the grid and snapping, and Play, Pause, Step and Stop at its right end); the second, whose buttons show their words (`Toolbar::labels`), holds the kind of scene (2D; 3D is greyed out until there is a 3D editor), what to create, and Reset layout at its right end. Outliner rows show the icon of their kind (`kindIcon()`, a folder for a group), after the place of the arrow, which a row without children keeps empty so that the rows of one depth line up; inspector headers show the icon of their component (`componentIcon()`) and its name in the accent color. The viewport's bar puts the icon of each tool before the step it snaps to, with what the number means as a tip.
- **Panels** are objects of their own (`Panel`: a title and the `DockArea` where the default layout puts it, with `build()` and `update()` of a `WindowPart`), and see the editor only through an `EditorContext` (the document, the actions, a `UiBuilder` that makes the window's widgets in its styles, the input and the App). A panel can be changed, replaced or left out without touching the others. Overlays, such as the file dialogs, are window parts over everything.
- **The layout**: each panel starts in its area, as the design has it (the outliner left, the viewport in the middle, the inspector right, the console below the viewport). Its tab can be dragged onto another area's tabs, to join them, or onto an edge of an area, to split it there, and the bars between areas move. `saveLayout()` and `loadLayout()` keep where the panels are as text, and Window > Reset layout brings the default back; the Window menu shows each panel's tab. A `LayoutFile` keeps that text in a file of the editor's settings: the stock editor reads `layout.json` from its user data directory before it builds the window, writes it each time the user moves a tab or a bar or resets the layout (`takeLayoutChanged()`), and once more when it closes, so the window opens as it was left; a missing file, or one that holds no layout, leaves the default.
- **Gestures**: a value dragged in the inspector is one step of the history until the user lets go of the mouse (the window closes the document's gesture then).

### Outliner

The entities of the scene as a tree, each with its name and its kind (`entityKind()`: Camera, Sprite, Tilemap, Light, or the first component that is not a common one). `outlinerRows(document, search, collapsed)` makes the rows without any UI: top entities by stable id, children in the order they were attached, and with a search only what matches, any case, with the parents that lead to it shown greyed. The panel shows them as a tree (`UiTree`) under a search field, an Add button and the names of its columns (Name, Type), with how many entities there are and how many are selected under it (`outlinerEntityCount()`), and keeps a row for each entity from one change to the next: a change brings in a row for a new entity, takes out that of one gone, and changes the words or the icon of a row whose entity changed, so dragging a value or an object changes no row and nothing flickers. In it, a click selects, Ctrl+click adds to the selection and Shift+click a range, an arrow opens and closes a parent, dragging a row onto another makes it a child of it (between rows, a child of their parent; onto the empty space below them, a top entity), and a right click opens the row's menu (Create child, Duplicate, Rename, Delete), each an edit. A name is typed in its row, in a field over it with all of the old name selected, after a double click on the row, F2 with one entity selected, or Rename: Enter or a click elsewhere keeps it, as one edit, and Escape the old one.

### Inspector

The name of the selected entity and each of its components, titled in words (`componentLabel()`: `PointLight2D` shows as "Point Light 2D") under a header that a click folds and unfolds, for every entity shown until it is unfolded, with every described field labeled in words (`fieldLabel()`: `flickerRate` shows as "Flicker rate") and edited by its type: numbers dragged sideways or typed (`UiNumberField`), whole numbers exactly and within what their type holds, vectors with one field an axis, each after a tag of its letter in the axis's color, rotations in degrees, colors as a patch of the color, its sRGB code to type (`#e8c170`, `colorFromHex()`) and its alpha from 0 to 1, booleans as a check, enumerations in a list by name, text in a field. A field the user is not using follows the document, so an undo shows in it. Another entity with the same components keeps the rows, which show its values; other components make them again, complete in the frame they are made. Each change is an edit of the document; Add component lists the components of the schema the entity does not have, and the x of a component takes it off. The members that a component's codec holds as assets (a sprite's texture, a text's font, a sound's clip) show their path above the fields, and a file of their kind dragged from the assets onto one sets it (`setCodecMember()`), as one step of the history; a file of another kind is not taken.

An inspector can show another entity than the selection (`InspectorOptions`): which entities, which components it shows and offers to add, and whether the name is above them. The Camera tab is one.

### Camera

A tab beside the Inspector (#1032), in two parts:

- **Scene camera:** the camera the game sees the scene through (`sceneCamera()`): the selected entity when it is the only one and has a `Camera`, else the camera of the main target with the lowest order. Its `Camera`, `CameraFollow`, `CameraLimits`, `CameraZoom` and `CameraShake` (`kCameraComponents`) show with the Inspector's own rows, so a change is the same edit, undone the same way, and the missing ones can be added. A camera's projection is not a described field, so neither tab edits it yet.
- **Editor camera:** how the viewport's camera moves (`ViewSettings`, a resource of the window): Pan speed, Zoom speed, and Whole pixels, which keeps the view's center on whole pixels of the view (`ViewCamera::onWholePixels()`) so that pixel art does not shimmer as it pans. They are the editor's, not the scene's, so they are not in its history.

### Viewport

The scene, drawn by the App into a texture of the panel's size through the editor's own camera (`App::setGameView()`, [renderer.md](renderer.md#render-targets)), with a grid whose step follows the zoom (`gridStep()`) and the axes in their colors. The wheel zooms around the mouse, the middle or right button pans, F (Frame selection on the main toolbar) moves the camera so the selection fills the view, or the whole scene without one (`framedBounds()`, `ViewCamera::frame()`), and a strip under the picture shows the world point under the mouse. With Lit unticked in its bar the view shows every sprite in its own colors, without the scene's lights and darkness (`ToolView::lit`), which stay as they are. While Stats is ticked, the top right corner of the picture shows the frame rate, the entities of the scene, the draw calls of the App's sprite pass (`App::spriteStats()`), the sprites and lights of the scene's last frame as the App extracted it, and the memory the editor uses (`platform::processMemoryBytes()`, read twice a second). With Colliders ticked the view draws the box of every `Collider` and the shape of every `Collider2D` (`scene::drawColliderOutline()`, which needs no solver), and with Cameras, on by default, what each orthographic camera of the scene sees at the game's aspect (the App's fixed scene resolution, else 16:9) and the rectangle of its `CameraLimits`. These are debug lines of the edited scene, so they change nothing that is saved. `ViewCamera` does the math without any UI. The grid and its axes are lines of the edited scene's `DebugUnderlay`, drawn under its sprites, and the selection and its handles lines of its `DebugDrawList`, over them, so all of them are drawn in the view only.

The left button selects (`view_tools.hpp`, which needs no UI either):

- **A click** picks what is drawn on top under the mouse (`pickEntity()`): the higher sprite layer, then the higher sort depth, then the smaller box. An entity without a sprite is a small square around its position. Ctrl adds to the selection or takes out of it.
- **A box** dragged from empty space selects the entities whose position is inside it (`entitiesInBox()`).
- **The tools**, Select, Move, Rotate and Scale on Q, W, E and R (`addViewportActions()`, on the main toolbar and the Edit menu), draw their handles at the middle of the selection: arrows for x and y and a square for both, a ring, or arms with square ends. `handleAt()` finds the handle under the mouse.
- **A drag** (`TransformDrag`) changes the Transform of every selected entity as one step of the history, whatever the number of frames. A child moves in the world, through the inverse of its parent's matrix. A turn or a scale goes around the middle of the selection, so the entities keep their places around each other.
- **Snapping** (`Snapping`, the bar above the view, Shift+G) puts the first selected entity on a whole step and moves the others with it. With *Pixels* the step is one pixel of the art, `1 / PixelSnap::pixelsPerUnit` (16 per unit when the scene sets none), so a sprite lands on the same pixel grid that the renderer snaps to. Turns snap to an angle, scales to a factor.

A panel can take the left button for a tool of its own (`ViewportTool`, set in the window's `ActiveViewportTool` resource): while it wants the mouse, the viewport hands it the mouse in world units each frame (`ViewPointer`), draws what it shows, and neither selects nor shows the handles. Panning and zooming stay the viewport's. The tilemap brush of [Tiles](#tiles) is one.

### Game

The scene, or the copy that plays, through its own cameras and with its UI, as the player sees it (`GamePanel`), a tab beside the viewport. While the game plays, the keyboard and the mouse are the game's here. The App draws the scene into one texture (`App::setGameView()`), so the views of the window share it through `SceneViews`: the shown view draws it, and when the viewport and the game are both shown, the one the mouse was over last; the other says that the scene shows in another view. A scene without a camera says so.

### Assets

The files of the project (`AssetsPanel`, a tab beside the console): the folders and files of the App's `assets://` mount (its directory, `MountTable::directory()`), read with `FileSystem::listDirectory()` by an `AssetBrowser`, which needs no window. Each is a tile with a preview of a picture, loaded in the background, or the icon of its kind (`assetKind()`: pictures, prefabs, scenes, sounds, fonts, animations, tilemaps and other files, by extension), and its name. The field above searches the names, the buttons beside it show one kind, and a double click goes into a folder (the arrow goes back up). The folder is read again twice a second (`AssetBrowser::refresh()`), so files added, written or removed show at once. A folder of a thousand files opens in one frame: 240 tiles are made at most, and the panel says how many more the search finds.

A tile is dragged (`UiDraggable`, the window's `AssetDrag` resource while it lasts): a picture dropped in the viewport makes an entity with a sprite of it where it was let go (`placeSprite()`), a prefab an instance (`placePrefab()`), snapped while drags snap; onto an asset field of the inspector it sets that field.

### Tiles

The brush of the selected tilemap (`TilesPanel`, a tab beside the console; `TileTool`, which needs no window). The first tilemap of the selection is the one painted, and stays it while nothing else is selected. The bar picks what a press in the viewport does: Paint (the cells the mouse goes over, the cells between two of its positions too), Rectangle (from the press to where it is let go, drawn as it goes), Fill (the connected area of the same tile, or of one terrain, up to the edge of the view), Erase and Pick (takes the tile under the mouse, or its terrain, and goes back to painting); a click on the chosen one gives the mouse back to selecting. Beside them the layer painted (a click goes to the next), Add layer, and New tilemap (an entity with a Tilemap of one layer and a Tilemap Renderer, selected). Every stroke, rectangle, fill and generation is one step of the history (the [tile edits](#edits)).

The palette shows the tiles of the map's tileset, each drawn from its texture, and its terrains by name: a tile paints itself, a terrain picks each tile from its neighbors as `paintTerrain()` does, which a test checks over 64 x 64 cells. Beside it, when the tileset is a [tileset file](renderer.md#tileset-files) (`.ttileset`, [ADR-0052](../adr/0052-tileset-files.md)), the picked tile's collision (solid, its shape, one way), the cell size, and the sides of the chosen terrain the tile is drawn for: a 3 x 3 grid of the neighbors the terrain's kind is chosen by (the four sides, all eight, or the four corners), whose middle takes the tile in or out of the terrain, as Godot marks a terrain's sides. Each change writes the file (`writeTilesetDef()`) as a step of the history (`Document::changeFile()`), which loads the tileset again at once, so the map shows it and undo takes it back.

Generate fills an area (from a cell, a width and a height) with land (2 to 4 kinds of ground, `noiseLayout()`) or rooms and corridors (`roomLayout()`) from a seed, the same area for the same seed and rules. Each kind is painted with the brush given to it (a click on its button gives it the brush's tile or terrain); a kind not given one takes the tileset's terrain of its number, else its tile (`TileGeneration::brushFor()`).

Tiles sit on their cells; sprites placed and moved in the viewport snap to the art's pixels while drags snap (*Pixels*), as above.

### Timeline

The clip that the selected entity's AnimationPlayer plays (`TimelinePanel`, a tab beside the console), a `.tclip` file ([ecs.md](ecs.md#property-animation)): a ruler of seconds, and one row for each field the clip animates with its keys on it. A press on the ruler or a row scrubs: the playhead moves there and the entity shows the clip at that time in the viewport. Play plays it at the speed of the frames, looping if the clip loops (the Loop check); Stop goes back to the start and gives the entity the values it had before, so showing a clip is never an edit of the scene. The game does not play meanwhile.

- **Key** writes a key on the selected row at the playhead with the value the entity has now: set the value in the Inspector, then key it (a key at that time is replaced). Add track adds a row for another field of the entity that a clip can animate (f32, Vec2, Vec3, Vec4 and Color fields, `scene::clipTargets()`), with a key at the playhead.
- A key is selected with a click, moved by dragging it (in steps of 0.01 s, one step of the history however long the drag), deleted, copied and pasted at the playhead on a row of a field as wide, and given its easing to the next key from the list of curves (a click on the easing button goes to the next). A row whose last key goes goes too; a clip keeps one key.
- New clip makes `assets://<name>.tclip` for an entity that plays none, with a key of its position at 0, and makes its AnimationPlayer play it.
- Every change writes the clip file as a step of the history (`Document::changeFile()`, `scene::PropertyClipDef` and `writePropertyClip()`), so undo takes it back and the game plays the file as the timeline showed it, which a test checks by saving the scene, loading it again and playing the clip there.

Sprite clips (`.tanim`, frames of a sheet) do not show in the timeline yet.

### Profiler

What the last frame spent its time on, as bars from the largest to the smallest (`ProfilerPanel`, a tab beside the console): the parts of `summarizeFrame()` for the CPU's main thread, with their milliseconds and share, and under them the GPU's passes when the device measures them. They change every 15 frames, so they can be read, and add up to the frame's time. A build without `TESERRA_WITH_PROFILER` says that it measures nothing.

### Console

The App's log as it comes, the newest 500 lines, each in the color of its level, filtered by the text typed in its field (`log::LogFilter`, shared with the debug UI's console); Clear empties it.

## The stock editor

`tools/editor` builds `teserra_editor_app`: the window with the standard actions and panels, and the engine's own components. It mounts the folder next to it as `editor://`, and stops the game time of the scene it edits, so nothing moves while it is edited until only the systems that show a scene run on it (#1026).

## Projects

A project is a folder with a `.tproject` file beside its assets folder ([ADR-0054](../adr/0054-projects-and-the-player.md)): the game's name, its window, the scene it starts with, the assets folder and the name of its save folder (`engine::ProjectSettings`, `parseProject()`, `writeProject()`).

```json
{"version": 1, "name": "Hunt the Wumpus", "window": {"size": [1280, 720]},
 "firstScene": "assets://levels/cave.tscene", "assets": "assets", "userDataName": "hunt"}
```

- **Open:** `teserra_editor_app hunt.tproject` mounts the project's assets folder as `assets://`, opens the first scene (`projectFilePath()` gives its file) and names the window after the game. A scene named on the command line opens instead.
- **Play outside the editor:** `teserra_player hunt.tproject` runs the project from its folder with the engine alone, as the export will (`projectAppConfig()`).
- **Export:** File > Export game (`addExportAction()`, `exportProject()`) writes `export/` beside the project: the player named after the game (`programName()`) with the libraries beside it, `game.tproject`, every file of the assets folder packed into `assets.tpak` by the pack tool's rules (`assets::packFiles()`), and the licence and third-party notices. Hidden files and autosaves stay out, and no editor code goes in. The console says where the game went, or why it did not. The export is for the system the editor runs on.

### Project settings

Project on the top toolbar, and in the Edit menu (`addProjectSettingsAction()`), opens a window over the panels (`ProjectSettingsWindow`) with the project's name, window size, whether the window can be resized, first scene and save folder. Apply writes the project file as one step of the document's history ([ADR-0053](../adr/0053-edits-of-files-in-the-history.md)), keeping what the window does not show, so Undo takes it back with the scene's edits and the open window shows it; the player and the next export read the file. A setting that does not read back, such as a first scene outside `assets://`, is named under the fields and nothing is written. The stock editor mounts the project's folder as `project://` for it. Without a project the action is greyed out.

Not yet: the start screen with recent projects, new projects from templates, and input bindings, layers and pixels per unit in the project settings.

