# Platform abstraction

The platform layer (`teserra_platform`, layer 1) hides the operating system and the windowing library. Everything above it is OS-neutral. Decisions: [ADR-0015](../adr/0015-windows-first-platform-abstraction.md), [ADR-0006](../adr/0006-glfw-behind-engine-interfaces.md).

## Scope

| v1 (v0.1) | Future |
|---|---|
| Windows 10/11 x64 supported | Linux (X11 + Wayland via GLFW) in v0.2; others later |
| Window (create, resize, close, content scale, title, cursor modes), OpenGL context provider | Multiple windows (editor), fullscreen modes, custom cursors |
| Keyboard and mouse input with per-frame edges, text input events | Gamepads (backlog), touch, IME composition |
| Monotonic clock and frame timer | High-resolution sleep / frame pacing helpers |
| File system: read/write whole files, executable and user-data directories | File watching (asset hot reload), async IO, packaged archives |
| Thread naming helper | Job system (separate module), thread affinity |
| Crash capture: a minidump or a backtrace when the process crashes ([below](#crash-capture)) | The report bundle and its opt-in upload (#358) |
| | Dynamic library loading (backlog, needed for C++ hot reload and plugins) |

## Interfaces

All public headers live in `engine/platform/include/teserra/platform/`.

```mermaid
classDiagram
    class Platform {
        <<interface>>
        +create(PlatformDesc) Result~unique_ptr~Platform~~$
        +createWindow(WindowDesc) Result~unique_ptr~Window~~
        +pollEvents(EventQueue&)
        +waitEvents(EventQueue&, timeout)
        +fileSystem() FileSystem&
        +clock() const Clock&
    }
    class Window {
        <<interface>>
        +framebufferSize() UVec2
        +contentScale() Vec2
        +setTitle(string_view)
        +shouldClose() bool
        +nativeHandle() NativeWindowHandle
        +openGlContext() OpenGlContext*
    }
    class OpenGlContext {
        <<interface>>
        +makeCurrent()
        +swapBuffers()
        +setSwapInterval(int)
        +getProcAddress(const char*) GlProc
    }
    class Input {
        +beginFrame()
        +processEvent(const Event&)
        +isDown(Key / MouseButton) bool
        +wasPressed(Key / MouseButton) bool
        +wasReleased(Key / MouseButton) bool
        +mousePosition() Vec2
        +mouseDelta() Vec2
        +scrollDelta() Vec2
        +text() string_view
        +axis2D(Key, Key, Key, Key) Vec2
        +isConnected(gamepad) bool
        +firstGamepad() optional~u32~
        +isDown / wasPressed / wasReleased(gamepad, GamepadButton) bool
        +stick(gamepad, GamepadStick) Vec2
        +axis(gamepad, GamepadAxis) f32
        +setGamepadDeadzones(GamepadDeadzones)
    }
    class Clock {
        <<interface>>
        +now() nanoseconds
    }
    class FileSystem {
        <<interface>>
        +readFile(path) Result~vector~byte~~
        +writeFile(path, bytes) Result~void~
        +exists(path) bool
        +stamp(path) Result~FileStamp~
        +executableDirectory() Result~string~
        +userDataDirectory(appName) Result~string~
    }
    Platform --> Window
    Window --> OpenGlContext
    Platform --> FileSystem
    Platform --> Clock
```

- **`Platform`** is an *abstract factory* for the windowing system and OS services. It owns the windowing library's global state (GLFW init/terminate) via RAII. It is created once by `engine::App` (or by a test) and passed by reference; it is **not** a singleton.
- **`Window`** exposes sizes in two units: window size (screen coordinates) and framebuffer size (pixels). The renderer only uses framebuffer size. `nativeHandle()` returns a tagged `NativeWindowHandle` (`{ kind; void* window; void* display; }`) so future backends (Vulkan surface creation) do not need GLFW.
- **`OpenGlContext`** is the only GL-aware interface outside the RHI backend. It contains no GL types (function pointers only) and is `nullptr` when the window was created without an OpenGL context (`WindowDesc::graphicsApi = GraphicsApi::None` for Vulkan/headless later).
- **Events.** `pollEvents()` translates OS/GLFW callbacks into engine `Event`s (`WindowResized`, `WindowCloseRequested`, `FocusChanged`, `KeyChanged`, `TextEntered`, `MouseButtonChanged`, `MouseMoved`, `MouseScrolled`, and for [gamepads](#gamepads) `GamepadConnectionChanged`, `GamepadButtonChanged`, `GamepadAxisMoved`) and appends them to an `EventQueue` (a reused vector of `std::variant`s). Nothing is delivered through user callbacks from inside GLFW, except the live-resize handler below.
- **Live resize** (#184). On Windows, dragging a window border runs the window system's own loop on the main thread until the mouse button is released, so `pollEvents()` does not return in between, and a window that nothing redraws shows its last frame cut off or stretched. `Platform::setLiveResizeHandler(f)` sets a function that the GLFW backend calls from inside `pollEvents()` / `waitEvents()` whenever the framebuffer gets a new, non-zero size there. The events of the poll so far, ending with that `WindowResized`, are already in the poll's queue; the handler finishes a frame with them and may clear the queue, which the poll goes on appending to. It is not called while it runs, nor outside a poll (`Window::setSize()`). The App sets it for the length of `run()`: each call finishes the frame whose poll is underway (events, updates, render, present) and begins the next, so a drag runs one frame per new size. Frames stop while the mouse holds still or moves the window without resizing it, as the window system sends nothing then; the next frame drops the fixed steps it missed, like after any stall.
- **Window modes** (#613, [below](#window-modes)). `Window::setMode()` switches between windowed, fullscreen and exclusive fullscreen, on a chosen monitor; `Platform::monitors()` lists the monitors and their video modes.
- **Waiting.** `waitEvents(queue, timeout)` sleeps until a window system message arrives or `timeout` passes, then works like `pollEvents()`; the GLFW backend uses `glfwWaitEventsTimeout`. The App calls it while the window is minimized, so a loop with nothing to draw does not spin. The default implementation does not wait.
- **`Input`** is backend-independent: it consumes `Event`s and records key and button edges per event, so `wasPressed()` means "went down since the last `beginFrame()`", and a tap shorter than a frame still reports both `wasPressed()` and `wasReleased()`. Key repeat creates no edges; `FocusChanged{false}` releases everything held. It also tracks the mouse position and per-frame movement, scrolling and typed text (UTF-8), offers `axis2D()` for WASD-style movement, and keeps the state of up to 16 [gamepads](#gamepads). It is a copyable value, and tests drive it with synthetic events.
- **Keys** are an engine enum `platform::Key` based on *physical* key positions (US layout names, like `Key::W`), plus `TextEntered` events for text; mouse buttons are `platform::MouseButton`. The GLFW backend translates codes in one table, `src/glfw/glfw_key_table.cpp`, whose `static_assert` fails the build if a `Key` has no mapping.
- <a id="gamepads"></a>**Gamepads** (#133) have one standard layout (`<teserra/platform/gamepad.hpp>`): `GamepadButton` (face buttons named by position, `South` is A on Xbox and Cross on PlayStation; bumpers, Back, Start, Guide, stick clicks, d-pad) and `GamepadAxis` (two sticks from -1 to 1 with +Y up as in [ADR-0024](../adr/0024-coordinate-conventions.md), two triggers from 0 to 1). The GLFW backend maps each controller onto it with GLFW's gamepad mappings (SDL's controller database), on Windows and Linux alike; joysticks without a mapping are ignored.
  - **Polled, then events.** GLFW reports gamepads by polling, not by callbacks. At the end of every `pollEvents()` the backend reads each of the 16 joystick slots and a portable `GamepadTracker` (`src/common/`) compares it with the previous poll: it emits `GamepadConnectionChanged`, then a `GamepadButtonChanged` for each button that changed and a `GamepadAxisMoved` for each axis that changed (raw values). A new gamepad reports what it already holds; a removed one reports only its disconnection. A press and release between two polls is not seen. Connections are logged with the controller's name. GLFW sets up joystick support on first use, which takes about 0.1 s on Windows (DirectInput); `Platform::create()` does it, so the first frame does not stall. Afterwards a poll of all slots takes microseconds.
  - **Input** keeps per-gamepad state: `isDown()`, `wasPressed()` and `wasReleased()` with edges as for keys, `stick()` and `axis()` with deadzones, `rawAxis()` without. Disconnecting releases the gamepad's buttons and rests its axes; losing window focus does not touch gamepads, since their state is polled, not lost. A gamepad keeps its index (0 to `kMaxGamepads - 1`) while connected; `firstGamepad()` is the lowest connected one, for single-player games.
  - **Deadzones** (`GamepadDeadzones`, default 0.2 for sticks and 0.1 for triggers): a stick's deadzone is radial, on the length of its direction, so a diagonal is not cut to an axis; past the deadzone the rest of the range is rescaled to 0..1, so small movements start at 0 and full deflection still reaches 1, and corner readings longer than 1 are clamped.
  - **Rumble** (#621). `Platform::rumble(gamepad, {.low, .high, .seconds})` runs the heavy and the light motor at strengths of 0 to 1 for a time and returns whether the gamepad took it; a new rumble replaces the one that runs, an empty one or `stopRumble()` ends it, and `canRumble()` says whether a gamepad is connected and can. GLFW cannot drive motors, so the backend does it per OS (`glfw_rumble_<os>.cpp`, like the native handles): on Windows through XInput, loaded at run time, for Xbox-style controllers (GLFW does not say which XInput user index a joystick is, so the n-th XInput joystick is taken to be the n-th connected user index); on Linux no controller rumbles yet (evdev force feedback comes later), so `canRumble()` is false and `rumble()` does nothing. The platform ends a rumble itself, counting the time between polls (`RumbleTracker`, portable and tested), stops it when the gamepad is unplugged, and stops every rumble when it is destroyed.
  - **Deadzones of one gamepad** (#853, part of #610). `Input::setGamepadDeadzones(gamepad, deadzones)` gives one gamepad deadzones of its own over the general ones, for a controller that drifts or a player who needs more room; `gamepadDeadzones(gamepad)` is what applies to it, `clearGamepadDeadzones(gamepad)` gives it the general ones again, and `stick()`, `axis()` and the actions that read them use it. They stay while the gamepad is disconnected, so a game can set them again when a player picks up another pad.
  - **Button prompts** (#583). A controller's buttons are the same everywhere, but what is printed on them is not, so `GamepadConnectionChanged::kind` says which kind of controller connected (`GamepadKind`: `Generic`, `Xbox`, `PlayStation`, `Nintendo`, `SteamDeck`). The GLFW backend reads it once per connection from the name of the controller's mapping (`gamepadKindFromName()`: "PS5 Controller" is PlayStation, "Steam Deck" is the Deck, and a name that says none of them is `Generic`, shown as an Xbox controller), and `Input::gamepadKind(gamepad)` keeps it while the gamepad is connected. `gamepadButtonLabel(button, kind)` and `gamepadAxisLabel(axis, positive, kind)` give what is printed: `South` is "A", "Cross" or, on a Switch controller, whose letters are the other way round, "B"; `LeftBumper` is "LB", "L1" or "L"; the right trigger "RT", "R2" or "ZR"; a stick half "Left Stick Up". `InputActions::prompt(id, input)` is what a "Press Cross to jump" shows: the label of the action's first source for the device used last (`lastDevice()`, `sourceFor(id, device)`), on the kind of the gamepad the actions read; `promptLabel(source, kind)` does it for one source. Replays keep the kind (format version 2; version 1 files still play, their gamepads `Generic`). Pictures of the buttons are a game's art; the label says which one to draw.
  - **Not yet:** remapping, and rumble on Linux.
- **Input actions** (`<teserra/platform/input_actions.hpp>`, #620, part of #583): `InputActions` names what the player does, "jump" and "move", and binds it to sources, so a game reads no key. A *button* action has `ActionSource`s (a `Key`, `MouseButton`, `GamepadButton` or an `AxisHalf`, one direction of a stick axis or a trigger); an *axis* action has `AxisSource { negative, positive }` pairs and gives -1 to 1; a *2D axis* action has `Axis2DKeys { left, right, down, up }` or a `GamepadStick` and gives a vector of length up to 1, +Y up (opposite keys cancel, a diagonal is normalized, a stick keeps `Input::stick()`'s radial deadzone). `update(input)` runs once a frame after the events and sets each action's `ActionState` (`isDown`, `wasPressed`, `wasReleased`, `value`, `vector`). A button is down when its strongest source reaches `kPressThreshold` (0.5); a press counts only when the action was not down already, so a second key does not press it again, and a tap between two polls still reports a press and a release. Gamepad sources read `setGamepad()`'s gamepad, or the first connected one. `bind()`, `unbind()` and `clear()` change an action at run time; `captureSource(input)` returns the first key, mouse button, gamepad button or pushed axis of the frame for a "press a key to bind" screen, `describe(source)` names a source for logs and rebind lists, and `lastDevice()` says whether the player is on keyboard and mouse or on a gamepad; `prompt(id, input)` names the key or the button for that device as it is printed on the player's controller ([button prompts](#gamepads)). `engine::App::actions()` owns one, updates it after the events, and each scene gets a copy as a resource like `Input`. Saved bindings (#621, `<teserra/engine/input_bindings.hpp>`): `engine::saveInputBindings(actions, SaveData)` writes every action's sources as JSON (`"Key:Space"`, `"Mouse:Left"`, `"Gamepad:South"`, `"Axis:LeftX-"`; a stick as `{"stick": "Left"}`), and `loadInputBindings()` reads them back over the defaults the game set in code: an action the file names gets exactly the sources written, one it does not name keeps its defaults, and an entry that does not read completely (an action the game no longer has, one of another kind, a source that is not a source) is skipped and counted, never half applied. A missing or corrupt file leaves the defaults and a file of another version is ignored, as the save data API does. The sources an action is defined with are its defaults (`defaults(id)`, `isDefault(id)`): `resetToDefaults(id)` gives one action its defaults back and `resetAllToDefaults()` all of them, for the buttons of a rebind screen. Rumble and text input events come next in #621.
- **Hold, toggle and hold time** (#610, accessibility). `setBehavior(id, ButtonBehavior{.toggle, .holdSeconds})` changes how a button action turns the input into its state, for players who cannot hold a key or hit one by accident. A *toggle* flips on each press: down until pressed again, so sprint or aim needs no held key (a tap between two polls flips it too, and `value()` is 1 or 0). A *hold time* makes the action go down only once the input was held that long, with `wasPressed()` once at that moment and `ActionState::holdProgress` (0 to 1) for a ring that fills; letting go early or a tap does nothing, and the time starts over at the next press. With both, the flip comes when the hold completes. `update(input, deltaSeconds)` takes the frame's length (the App passes it, 0.25 s at most); without it a hold time never completes. The behavior is part of the saved bindings: `saveInputBindings()` writes `"toggle"` and `"holdSeconds"` for an action whose behavior is not the plain one, and `loadInputBindings()` applies them when the entry has them (a value of the wrong type skips the whole entry, as for a bad source), so an action the player left alone keeps the behavior the game gave it.
- <a id="binding-presets"></a>**Binding presets** (#610, accessibility; `<teserra/platform/input_presets.hpp>`). A `BindingPreset {name, remaps}` is a table of `SourceRemap {from, to}`; `applyBindingPreset(actions, preset)` gives every action its defaults, each source looked up once in the table (so a table may swap two keys), and binds a source that two sources move to once. It starts from the defaults every time, so presets do not stack, and `resetAllToDefaults()` undoes one; behaviors stay. The result is saved like any rebinding. `leftHandPreset()` and `rightHandPreset()` are the one-handed layouts: each key of one half of a US keyboard that has a key in the same place on the other half becomes that key (J and F, O and W, 8 and 3, Enter and Caps Lock, the right and left Shift, Control and Alt), and the left hand's preset also turns the arrows into W, A, S and D. Keys are physical positions, so the layouts hold on AZERTY too. Mouse buttons and gamepads stay. `bindingConflicts(actions)` lists the pairs of actions that a preset or a rebinding left on one source (a button, an end of an axis or one of a direction's keys), for a settings screen to warn about.
- **`Clock`** returns monotonic time as `std::chrono::nanoseconds`. `SteadyClock` wraps `std::chrono::steady_clock` (high resolution and monotonic on all supported platforms) and is what `Platform::clock()` returns. It is an interface for testability (a `ManualClock`, advanced by hand, drives loop and fixed-step tests, and a test platform can return one), not for portability.
- **`FrameTimer`** and **`FixedStepAccumulator`** are plain values fed explicit times. `FrameTimer::tick(clock.now())` gives the frame delta, the elapsed time and an FPS value averaged over 500 ms windows. `FixedStepAccumulator::advance(delta)` returns how many fixed steps (default 1/60 s) to run this frame, carries time below one step over to the next frame, and drops whole steps beyond `maxStepsPerFrame` (default 5) after a stall, so a slow simulation cannot fall into a spiral of death.
- **`FileSystem`** (`<teserra/platform/file_system.hpp>`) reads and writes whole files, opens files for reading in ranges, and lists what a directory holds (`listDirectory()`: the folders first, then the files with their stamps, each part by name), for the editor's asset browser (#1023). `NativeFileSystem` is the operating system's; `Platform::fileSystem()` returns one, may be used from any thread, and tools and tests can create their own. It is an interface so that tests can use another file system (an in-memory one for asset loaders).
  - **Paths** are UTF-8 `std::string_view`s at the API ([ADR-0015](../adr/0015-windows-first-platform-abstraction.md)). Inside, `std::filesystem::path` is built from a `std::u8string_view`, never from a `std::string`, which Windows would read in the ANSI code page. Invalid UTF-8, an empty path or a null character is `InvalidArgument`, checked before `std::filesystem` sees the path, so it never throws.
  - **Directories:** `executableDirectory()` and `userDataDirectory(appName)` (`%APPDATA%\<appName>` on Windows, created if missing) return absolute paths with `/` separators and no trailing separator, so `dir + "/save.dat"` works on every OS. `appName` must be one directory name that is valid on every supported OS.
  - **`openRead`** opens a file for reads at any offset: the `FileReader` it returns has `size()` and `read(offset, bytes)` and keeps the file open until it is destroyed, so a pack file reads one entry without reading the whole archive ([assets.md](assets.md#pack-files)). It fails as `readFile` does; a range past the end is `InvalidArgument`. A reader is used by one thread at a time.
  - **`writeFile`** writes `<path>.tmp` and renames it over the file, so a crash during the write keeps the previous content. It does not create parent directories.
  - **`stamp`** returns a `FileStamp`: the last write time, in nanoseconds since an epoch the file system chooses, and the size. A change in either means the file was written. Asset hot reload compares stamps ([assets.md](assets.md#hot-reload)), which works the same on every OS without a change-notification API.
  - **Errors** name the path: `NotFound`, `AccessDenied`, `InvalidArgument` (also for a directory), `IoFailure`.
  - **OS-specific** are only `executableDirectory()` and `userDataDirectory()`, in `src/windows/file_system_windows.cpp`; reading, `openRead()`, writing, `exists()` and `stamp()` are portable (`src/common/native_file_system.cpp`).
- **Crash capture** (`<teserra/platform/crash_handler.hpp>`, #554): `installCrashHandler({.directory = ...})` makes the process write a report into the directory (created if missing) when it crashes, then end as it would have; see [Crash capture](#crash-capture).
- **`DynamicLibrary`** (`<teserra/platform/dynamic_library.hpp>`) loads a shared library (a DLL, a shared object) at run time, the primitive for plugins and C++ hot reload. `DynamicLibrary::open(path)` takes a UTF-8 path and returns a move-only owner that unloads the library when it dies; a moved-from object is closed. `symbol(name)` returns the address of an exported name and `function<int(int, int)>(name)` the same as a typed function pointer (the type is not checked). The handle is a `void*` (`HMODULE`, or what `dlopen` returns), so no OS header reaches the interface.
  - **Paths:** pass an absolute path, for example from `FileSystem::executableDirectory()`: a name without a directory is looked up in the OS's search path, which differs between systems and can be changed from outside.
  - **Errors** name the path (and the symbol): `InvalidArgument` (an empty path or name, or a library that is not open), `NotFound` (the library or one it needs, or the symbol), `AccessDenied`, `InvalidData` (not a library this program can load; Windows only, Linux reports it as `IoFailure` with the loader's text), `IoFailure`.
  - **OS-specific** are only `openLibrary`, `findSymbol` and `closeLibrary` (`src/common/dynamic_library_os.hpp`), in `src/windows/dynamic_library_windows.cpp` and `src/posix/dynamic_library_posix.cpp`; arguments, ownership and moving are portable (`src/common/dynamic_library.cpp`). Functions to export from a library need C linkage (`extern "C"`) so that their names are not decorated.
  - **Not yet:** unloading and reloading a library while its code runs, which is the hot reload system's job.
- **Platform services** (`<teserra/platform/services.hpp>`, #608): achievements, stats, rich presence and the overlay of a store or chat client behind one interface; see [Platform services](#platform-services).
- **`systemInfo()`** (`<teserra/platform/system_info.hpp>`, #575) tells the machine: `osName`, `cpuName`, `logicalCores` and `memoryBytes`, read once and cached; see [System information](#system-information).
- **Threading:** use `std::thread`/`std::jthread`, `std::mutex`, `std::atomic`, `std::condition_variable` directly. The platform layer adds only `setCurrentThreadName()`. All window and event functions must be called on the main thread (asserted in debug builds).

## Window modes

`<teserra/platform/window.hpp>`, #613 (part of #584).

- **Modes** (`WindowMode`). `Windowed`; `Fullscreen`, which covers a monitor at its current video mode without switching it, what players call borderless fullscreen, so switching is quick and the desktop is left alone; and `ExclusiveFullscreen`, which switches the monitor to a requested `VideoMode` (size and refresh rate) first, for a lower resolution than the desktop's.
- **Monitors.** `Platform::monitors()` lists them, the primary one first, each as a `MonitorInfo`: name, position on the virtual desktop, current `videoMode`, available `videoModes` (sorted and without repeats, since GLFW lists a mode once per color depth), content scale and whether it is the primary one. `WindowModeOptions::monitor` and `Window::monitorIndex()` index this list.
- **Switching.** `Window::setMode(mode)` covers the monitor the window is mostly on (`monitorWithLargestOverlap()`, the nearest one when it is off every screen); `setMode(mode, {.monitor = 1})` covers another one, and `{.videoMode = {{1280, 720}, 60}}` picks the available mode closest to a request (size first, then refresh rate, `closestVideoMode()`). Going back to `Windowed` restores the position and size the window had before it went fullscreen. A `WindowResized` event follows each change, so the swapchain and the scene target follow as for any resize.
- **GLFW.** Both fullscreen modes use `glfwSetWindowMonitor()`: with the monitor's own video mode it does not change the display, and it works on Wayland, where a window cannot position itself, which an undecorated window the size of the screen would need.
- **Start fullscreen.** `WindowDesc::mode` and `AppConfig::windowMode` (with `windowModeOptions`), and the engine flag `--fullscreen`. The window is made first and goes fullscreen afterwards, so leaving it returns to `windowSize`.
- **Not mode-aware:** a window or platform that cannot change its mode (the headless test ones) reports `Windowed`, no monitors, and ignores `setMode()`. Without any monitor `setMode()` logs a warning and does nothing.
- **Vsync** changes at run time through the swapchain (`rhi::Swapchain::setPresentMode()`, `engine::App::setVsync()` and the console variable `render.vsync`, #615).
- **Saved display settings** (#615, `<teserra/engine/display_settings.hpp>`). `DisplaySettings {mode, monitor, videoMode, vsync, windowSize}` is one JSON file through `assets::SaveData`, such as `user://display.json` (version 1, a corrupt file kept as `.bad`, a file of another version ignored). `AppConfig::displaySettingsFile` names it: the App reads it after the mounts exist and before it creates the window, so the window opens in the mode and size the player chose, without a flash of the default one, and replaces `windowMode`, `windowModeOptions`, `windowSize` and `vsync` with it (`--fullscreen` still wins for the mode). Members that cannot be used (an unknown mode, a size of 0 or beyond 16384, a monitor that is not connected) are skipped one by one and the rest applies; a missing or corrupt file leaves the config as it is. `App::displaySettings()` says how the game is shown now (the size of the window is the last one it had while windowed, even in fullscreen), `App::applyDisplaySettings()` changes it at run time, `App::saveDisplaySettings()` saves it, and `AppConfig::saveDisplaySettingsOnExit` (on) saves it when `run()` ends. The video mode of exclusive fullscreen is the one asked for through the file or `applyDisplaySettings()`; a window mode set straight on the window with a video mode leaves it 0 x 0, the monitor's own.
- **Debug UI** (#615): the **Display** window has the controls for the mode, the monitor, the video mode of exclusive fullscreen and vsync, next to the Renderer window.

### Window properties

`<teserra/platform/window.hpp>`, #614 (part of #584). Every one of these is a `Window` virtual with a default, so a window that cannot do it (the headless and test windows) ignores it; a window system that cannot (Wayland has no positioning, and no icons) ignores the call too.

- **Placement.** `position()` and `setPosition()` in screen coordinates on the virtual desktop; `setSizeLimits(minimum, maximum)` bounds what the user can resize to (an empty `optional` removes a limit); `maximize()`, `minimize()`, `restore()` and `isMaximized()`, `isMinimized()`; `setAlwaysOnTop()` and `isAlwaysOnTop()`. A `WindowResized` event follows each size change.
- **Icon.** `setIcon(images)` takes `WindowImage`s, raw 8-bit RGBA with rows from the top and `size.x * size.y * 4` bytes (checked), in several sizes; the system picks the closest, and an empty list brings back the default. The platform layer sits below the assets layer, so it takes pixels and the game decodes the image.
- **Cursor mode** (`CursorMode`). `Normal`; `Hidden` (invisible over the window); `Captured` (invisible and locked, raw mouse motion where there is some): `MouseMoved` positions keep going without a limit, so the difference of two positions is the relative movement and `Input::mouseDelta()` is right for a first-person or drag camera; `Confined` (visible, unable to leave the window).
- **Cursor picture.** `setCursorShape()` shows a standard one (`CursorShape`: arrow, text, crosshair, hand, resize horizontal, vertical and all, not allowed), `setCursorImage(image, hotspot)` a custom one with the pixel to point with. The window owns it until it is replaced or the window is destroyed.
- **Clipboard** (#621). `Window::clipboardText()` and `Window::setClipboardText()` read and write the text on the system clipboard as UTF-8, for the paste and the copy of a text field (GLFW's clipboard string). A window that cannot reach a clipboard (a test window, a window system without one) reads empty and ignores the write. IME composition is not covered: GLFW reports the characters of a composition once they are committed, as `TextTyped`.

## Crash capture

The first piece of crash reporting (#358). `installCrashHandler()` is called once, on the main thread, before other threads start; calling it again only changes the directory. Once a report is written, `Crash report: <path>` goes to stderr. Reports are named `crash-<UTC yyyymmdd-hhmmss>-<process id>.<dmp|txt>`.

| | Windows | Linux |
|---|---|---|
| Report | A minidump (`.dmp`): the stacks of all threads, the memory they point to, thread times, loaded and unloaded modules. If dbghelp cannot read all of that (a partial copy, seen on a CI runner), the file is written again as a smaller dump of the stacks and modules, and once more without the exception record (which dbghelp rejects with `0x800706f8` on some machines); if all three fail, the message names the last error (`failed with error 0x...`). Open it in Visual Studio or WinDbg with the build's PDBs. | A text file (`.txt`): the signal, the faulting address, the process and a backtrace of the crashing thread as `binary(+offset)`; `addr2line -e <binary> <offset>` resolves them. |
| Caught | Unhandled exceptions: access violations, stack overflows, illegal instructions, divide by zero. `abort()` (so a failed `TESERRA_ASSERT` or `TESERRA_FATAL` with the default handler, and `std::terminate`), reported as `STATUS_FATAL_APP_EXIT`. | `SIGSEGV`, `SIGBUS`, `SIGFPE`, `SIGILL`, `SIGABRT` (which `abort()` raises). |
| How | The unhandled exception filter only hands the exception to a writer thread started at install and waits: the crashing thread may have no stack left or hold the heap's lock. `abort()` raises no exception, so its `SIGABRT` handler captures the context and takes the same path. The Debug CRT's "abort() has been called" box is turned off, as it would wait before the report. | The handler runs on an alternate signal stack (so a stack overflow on the main thread still has one) and only calls async-signal-safe functions; `backtrace()` runs once at install, as its first call allocates. Then the signal's default action ends the process, so its exit status still says how it died. |

**Not caught,** because no handler runs: fast fails (`__fastfail`, `/GS` buffer overrun checks), `SIGKILL`, and crashes under a debugger, which stops at them instead. On Linux a stack overflow is caught on the thread that installed the handler; other threads have no alternate stack. A crash while another thread is writing the report waits for it. Sanitizers report these crashes themselves, so the crash tests are not built with them.

### Crash bundles

A crash handler cannot gather facts while the process falls apart, so the facts are written ahead and the next start puts them with the report (`<teserra/platform/crash_bundle.hpp>`, #358):

- **`writeCrashSession(directory, fields)`** writes `session-<process id>.txt` (one `key: value` line a field) at start; writing again replaces it, so a fact learned later, such as the GPU, is added by writing them all. **`endCrashSession(directory)`** removes it when the run ends normally, so what is left in the directory belongs to a run that did not.
- **`CrashReplayWriter::open(directory, header)`** starts `replay-<process id>.trpl`, and `writeFrame(delta, events)` appends each frame and hands it to the operating system at once, so what a crash cuts short is at most the frame being written ([crash replays](ecs.md#determinism), #605). `endCrashSession()` removes it too; close the writer first.
- **`bundleCrashReports({.directory, .logFile})`** makes a folder `pending/<crash-time-pid>/` of every crash report in the directory: `report.dmp` or `report.txt` (moved), `session.txt` (the session file of the process named in the report, moved), `replay.trpl` (its replay, moved) and `log.txt` (the last 64 KiB of the log, from the start of a line). It returns the bundles oldest first, and returns those of an earlier call again until something takes them away, which is the sending step of #358. A report that cannot be moved stays and is tried again; a session file or replay nobody claims is removed after a week (the run was killed).

The bundle is plain files on purpose: the upload, a bug report attachment or a look with a text editor need no format of the engine's.

**Tests:** `crash_probe.cpp` installs the handler and crashes in the way its argument asks (`null-write`, `abort`, `fatal`, `stack-overflow`); `teserra_add_abort_test` expects the `Crash report:` line, printed only once a non-empty report exists. `crash_report_test.cpp` covers the report names and the directory.

**In an App:** `engine::App` installs the handler itself (`AppConfig::crashReports`, on by default) once its mounts exist, with the `crashes` folder of `user://` as the directory, so a game that sets `AppConfig::userDataName` gets reports in `%APPDATA%\<name>\crashes` (`~/.local/share/<name>/crashes` on Linux) without a line of its own. Without a `user://` mount there is nowhere to write and nothing is installed. It happens before the job system starts its workers, because on Linux only the installing thread gets the alternate signal stack. The App then makes bundles of the crashes of earlier runs ([Crash bundles](#crash-bundles)) and logs one warning for each (`The game crashed in an earlier run: <folder>`), writes the session file of this run (`game`, `engine`, `build`, `machine`, and `backend`, `gpu` and `driver` once the device exists) and removes it when the App is destroyed.

**Not yet:** the opt-in upload of the bundles and the triage tooling are the next pieces of #358.

## System information

`platform::systemInfo()` returns a `const SystemInfo&` that is read from the OS on the first call (thread-safe), and `describeSystem(info)` writes it as one line for logs, e.g. `Windows 11 Home (10.0.26300), 13th Gen Intel(R) Core(TM) i5-13420H, 12 logical cores, 8 GB RAM`. `engine::App` logs that line once at startup (`Machine: ...`), so every `teserra.log` says where it ran; the crash report bundle of #358 and bug reports use the same facts. A fact the OS does not tell is an empty string or 0, never an error.

| | Windows | Linux |
|---|---|---|
| OS | `ProductName` of the registry ("Windows 10" corrected to "Windows 11" from build 22000, which still says 10) and the version of `RtlGetVersion`, which a manifest cannot make lie as it does `GetVersionEx` | `PRETTY_NAME` of `/etc/os-release` (else `NAME` and `VERSION`, also in `/usr/lib/os-release`) |
| CPU | `ProcessorNameString` of the registry | `model name` of `/proc/cpuinfo` (`Hardware`, then `Model`, on ARM boards) |
| Cores | `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)`, which also counts the groups of machines with more than 64 | `sysconf(_SC_NPROCESSORS_ONLN)` |
| Memory | `GlobalMemoryStatusEx` | `MemTotal` of `/proc/meminfo` |
| Memory the program uses (`processMemoryBytes()`, read on each call) | the working set of `K32GetProcessMemoryInfo` | the resident pages of `/proc/self/statm` |

`processMemoryBytes()` is read again on each call, for counters such as the editor's (#1030), which ask a few times a second. The parsers of the Linux files are portable functions (`src/common/system_info.cpp`) with tests on sample text that run on every OS; only the OS calls are in `src/windows/system_info_windows.cpp` and `src/linux/system_info_linux.cpp`. The GPU and its driver come from the RHI device, not from here.

## Platform services

`<teserra/platform/services.hpp>` (#608, [ADR-0046](../adr/0046-platform-services.md)) is what a store or a chat client gives a game, behind one interface, so that a game is written once and runs with any of them or none.

- **`Services`** is an interface of pure virtual functions in small parts: lifetime (`name()`, `status()` `Offline` or `Connected`, `update()` once a frame, `pollEvents()`), the player (`user()`, `deviceKind()`, `isOverlayActive()`), achievements (`unlockAchievement()`, `clearAchievement()`, `isAchievementUnlocked()`), stats (`setStat()` with an `i32` or `f32`, `stat()`, `storeStats()`) and presence (`setPresence(Presence)`, `clearPresence()`). Ids are the store's own strings. An implementation answers a part its service lacks with a no-op or an empty query, and no call fails, so a game never branches on the store. Events are `OverlayChanged` and `ServiceStatusChanged`. Main thread only.
- **`Presence`** holds what stores and chat clients show: two lines (`state`, `details`), start and end times in Unix seconds, a large and a small image key with tooltips, and a party size and maximum. Each service sends what it supports.
- **`NullServices`** is no service: offline, every call does nothing, every query is empty.
- **`FakeServices`** keeps achievements, stats and the presence in memory and records every call as text (`"unlockAchievement ACH_WIN"`, `"setStat goblins 12"`), for tests and for running a game's achievement logic without a store. A test sets its user and device and raises the overlay and status events; while it is offline, calls do nothing.
- **`ServiceSet`** holds several services and forwards every call to each, in the order they were added, so one `setPresence()` reaches every client that shows presence. A query answers with the first service that knows (`isAchievementUnlocked()` from the first service that has achievements), `status()` is `Connected` when any service is, and `isOverlayActive()` when any overlay is open. With none it behaves as `NullServices`.
- **In the App:** `App::services()` is the App's `ServiceSet`, updated once a frame before the frame's events; each scene gets it as a `GameServices` resource (`ctx.resource<platform::GameServices>().services->unlockAchievement(...)`), and `App::serviceEvents()` holds what the services reported in the frame. `AppConfig::services` (`ServicesSettings`) starts Steam when its library is next to the executable (`steam`, on by default, and `steamAppId` for development builds); without the library the game runs without Steam, which is logged only when `steamAppId` is set. Steam starts before the window and the device, so its overlay can hook the device, and is shut down after them.
- **The overlay pauses the game** (`pauseOnOverlay`, on by default, as Valve asks of games): while a service's overlay is open the active scene's `Time` advances by 0 and no fixed step runs, but frames are still drawn under it; the keys held when it opens are released, since the overlay takes the keyboard. `App::isOverlayPaused()` says so; `AppCallbacks` still get the real time. A replay keeps whether the overlay was open in each frame, so it pauses where its run did, and an overlay over the replay itself does not count (#934).
- **On-screen keyboard:** `showTextInput(TextInputRequest)` asks a service for its keyboard next to a text field (a rect in window coordinates); the keys it sends arrive as ordinary key and text events, so the field needs nothing else. `ServiceSet` asks each service until one shows one. The App asks once each time a `UiTextInput` takes the focus while the player is on a gamepad (`InputActions::lastDevice()`) or on a Steam Deck (`deviceKind()`), with the field's rect from the last layout (`scene::uiToWindow()`); Steam shows its floating keyboard there on a Deck and in Big Picture.
- **Shipping:** `teserra_steam_library()` and `teserra_steam_build_scripts()` (`cmake/TeserraSteam.cmake`) copy the Steam library next to the game and write steamcmd's upload scripts; [exporting a game](../guides/exporting-a-game.md#shipping-on-steam) walks through it, Auto-Cloud included.
- **UI on a handheld:** while a service's `deviceKind()` is `SteamDeck`, the App puts `ServicesSettings::handheldUiScale` (1.5 by default, 1 turns it off) into every scene's `UiSettings::deviceScale`, which multiplies the player's own UI size (`AccessibilitySettings::uiScale`): a 7-inch screen held close gets a larger UI than a monitor of the same pixels, and the player's setting still works on top. The product stays within the player's limits (`kMinUiUserScale` to `kMaxUiUserScale`).
- **Glyphs:** `glyphPath(source)` is the path of an image file of a gamepad source (a button, or half of an axis) as it looks on the controller in the player's hands, drawn by the service; empty for a key or a mouse button and without a service that draws glyphs. `promptGlyph(actions, id, services)` gives the glyph of a button action's first gamepad source while the player is on a gamepad, and `App::promptGlyph(actions, id)` loads it as a texture, the same asset for the same picture, for a prompt such as "Press [glyph] to jump"; where it is a null asset, the prompt shows `InputActions::prompt()`'s text.
- **Not yet:** the editor's settings (ADR-0046 lists the order).

### Discord

`makeDiscordServices({.applicationId}, clock)` (`<teserra/platform/discord_services.hpp>`, #609) shows the presence in Discord over its local IPC, written in the engine, so a game ships no Discord library. `ServicesSettings::discordApplicationId` makes the App add it; the image keys are the ones uploaded for that application on Discord's developer portal.

- **Transport:** frames of a little-endian opcode (handshake, frame, close, ping, pong), a length and a JSON body (`src/common/discord_ipc.hpp`), over the named pipe `\\.\pipe\discord-ipc-<n>` on Windows and the Unix socket `discord-ipc-<n>` on Linux, in `$XDG_RUNTIME_DIR` (or `TMPDIR`, `TMP`, `TEMP`, `/tmp`) or the folders of Discord's Flatpak and Snap packages; `<n>` is 0 to 9, the first that answers. Reads never wait, and writes are a few hundred bytes to a local pipe, so it runs in `update()` on the main thread.
- **States:** offline while Discord does not run, looking for it again every `retryInterval` (5 s); after the handshake, connected once Discord answers READY, with a `ServiceStatusChanged` for each change. A ping gets its pong; a close, an error or a broken stream goes back to offline, and the presence is sent again on the next connection.
- **Presence:** `SET_ACTIVITY` with the two lines, the start and end times in milliseconds, the image keys and tooltips, and the party size; empty fields are left out and `clearPresence()` clears the activity. Discord takes five updates every twenty seconds, so the newest presence is sent at most every 4 s (`kDiscordPresenceInterval`), and only when it changed.
- **Only presence:** achievements, stats, the player and the overlay are no-ops; queries are empty.
- **Tests:** the protocol and the service run against a fake connection on every OS, and the Linux socket against a socket of the test's own.

### Achievements

A game lists its achievements and stats in a `.tachieve` file (`<teserra/assets/achievements_file.hpp>`, JSON inside, [ADR-0039](../adr/0039-own-file-extensions.md)), named by `ServicesSettings::achievementsFile`:

```json
{
  "version": 1,
  "stats": [{"id": "goblins", "name": "Goblins defeated", "kind": "int"}],
  "achievements": [{"id": "ACH_FIRST_GOBLIN", "name": "First blood", "description": "Defeat a goblin.",
                    "unlock": {"stat": "goblins", "atLeast": 1}}]
}
```

- **Ids are the store's** (the ones entered on the Steamworks partner site); `name` and `description` are for people and the debug UI, and `hidden` marks a secret achievement. A stat's `kind` is `"int"` (the default) or `"float"`.
- **Unlock rules:** an achievement with `"unlock": {"stat", "atLeast"}` unlocks once its stat reaches the value. The App applies the rules once a frame after the updates (`AchievementsFile::unlockReached()`), through every service, and stores the stats when it unlocked one so the store shows it; an achievement no service knows yet (Steam before the player's stats have come) waits for a later frame. A game that counts goblins only calls `setStat("goblins", count)`.
- **Reading:** `AchievementsFile::parse()` refuses, with a message that says why, a file of another version, an entry without an id, an id listed twice, an unknown stat kind and a rule whose stat is not in the file. The App logs such a file and runs without it.
- **Debug UI:** the **Services** window lists the services (status, player, overlay), the achievements with how they unlock and their state as the services report it, with a button to unlock or lock one while testing, and the stats with their values (`debugui::ServicesWindow`).

### Rich presence

A game can give its presence as data, a `.tpresence` file (`<teserra/assets/presence_file.hpp>`, JSON inside, #609) named by `ServicesSettings::presenceFile`, whose fields name values in braces:

```json
{
  "version": 1,
  "state": "Level {level}",
  "details": "{goblins} goblins left",
  "largeImage": "forest", "largeImageText": "{zone}",
  "party": "{players}", "partyMax": "4",
  "elapsed": true
}
```

- **Values:** the game sets them where they change, `app.presence().set("goblins", 12)` or, from a scene system, `ctx.resource<platform::GameServices>().presence->set("level", 3)` (`platform::PresenceValues`, strings or whole numbers). It never builds a `Presence` or calls `setPresence()`.
- **Filling:** every field is a template (`platform::fillPresenceText()`): `{name}` is the value of `name`, or nothing when it was never set, and `{{` and `}}` are braces. `party` and `partyMax` give the party when both fill to whole numbers above 0. With `elapsed`, the presence counts from the start of the run.
- **Sending:** once a frame after the updates, the App fills the file and calls `setPresence()` on every service when a value changed since the last time (`PresenceValues::revision()`), so a value set each frame to the same thing sends nothing. The services keep their own limits (Discord's 4 s).
- **Reading:** `PresenceFile::parse()` refuses another version, a field that is not a string, and an `elapsed` that is not a boolean, with a message that says why; the App logs a file it cannot read or use and runs without it. Every field is optional, and members the engine does not know are ignored, so the editor can keep its own.

### Steam

`openSteamServices({.libraryPath, .appId})` (`<teserra/platform/steam_services.hpp>`) returns Steam as a `Services`. The engine never includes a Steamworks header and never links Steam: it loads the Steam API library with `DynamicLibrary` and calls its flat C functions, so no build needs the SDK and one executable runs with Steam and without it.

- **The library** is the one the game ships next to its executable, copied from the Steamworks SDK under Valve's license and never stored in the repository: `steamLibraryFileName()` is `steam_api64.dll` on Windows and `libsteam_api.so` on Linux. The functions the engine calls are listed once, with their signatures, in `src/common/steam_api.hpp`; an interface's accessor carries a version in its name (`SteamAPI_SteamUserStats_v012`) and the newest listed is tried first. A library without one of the required functions is `Unsupported`, which names it.
- **Starting:** `appId` (not 0) is set as the process's `SteamAppId` and `SteamGameId` before `SteamAPI_InitFlat`, for a development build started outside Steam, in place of a `steam_appid.txt`; an exported build passes 0 and Steam takes the id from the client that started the game. When Steam does not start (no client, the app not owned, versions that do not match) the error is `DeviceFailure` with Steam's reason, and the game goes on without it.
- **Callbacks** are read by manual dispatch in `update()`: the overlay (`GameOverlayActivated_t`, an `OverlayChanged` event once per change) and the player's stats (`UserStatsReceived_t`). Achievement and stat writes made before the stats have come wait and are made in order when they come, because Steam refuses them before; queries are empty until then. A library that loads stats on its own (no `RequestCurrentStats`) is ready at once.
- **Steam Input** gives the glyphs, when the library has `SteamAPI_SteamInput_v006` and its functions: it starts with the service, runs each `update()` (manual dispatch does not run it), and reads the first connected controller. A source is turned into the Xbox input it is (South is A, Start is Menu, the left stick's up is its north), which `GetActionOriginFromXboxOrigin` maps to the same input on that controller and `GetGlyphPNGForActionOrigin` draws, at the medium size. The guide button has no glyph.
- **Presence** is Steam's rich presence `status`: the two lines as `"state - details"`. Steam shows images, times and parties only through its own localization tokens, which are left out. `user()` is the persona name and the 64-bit Steam id; `deviceKind()` is `SteamDeck` on a Deck.
- **Shutting down:** destroying the service calls `SteamAPI_Shutdown` and unloads the library, on the thread that opened it.
- **Tests** run in CI without Steam against `tests/fake_steam_api.cpp`, a library that exports the same functions, checks the interface pointers it gets and records each call.

## Selection mechanism

There is exactly one window backend (GLFW) in v1, and one OS implementation per platform. Selection is **compile-time, in CMake**, never by `#ifdef` in shared code:

```cmake
# engine/platform/CMakeLists.txt (illustrative)
teserra_add_module(platform LAYER 1 DEPENDS core)
target_sources(teserra_platform PRIVATE src/common/input.cpp src/common/event_queue.cpp)

set(TESERRA_WINDOW_BACKEND "GLFW" CACHE STRING "Window backend")
if(TESERRA_WINDOW_BACKEND STREQUAL "GLFW")
    target_sources(teserra_platform PRIVATE src/glfw/glfw_platform.cpp src/glfw/glfw_window.cpp
                                            src/glfw/glfw_key_table.cpp)
    teserra_link_third_party(platform PRIVATE glfw)
endif()

if(WIN32)
    target_sources(teserra_platform PRIVATE src/windows/file_system_windows.cpp
                                            src/windows/thread_windows.cpp)
elseif(UNIX)
    target_sources(teserra_platform PRIVATE src/posix/file_system_posix.cpp
                                            src/posix/thread_posix.cpp)
endif()
```

`Platform::create()` is implemented by the selected window backend. If a second backend appears (SDL3), it is another CMake choice behind the same interface.

### Directory rules

```text
engine/platform/
├── include/teserra/platform/   # Interfaces and portable types only
├── src/common/                 # Portable implementation (Input, EventQueue, Clock)
├── src/glfw/                   # Only place GLFW headers are included
├── src/windows/                # Only place <windows.h> is included
└── src/posix/                  # Linux/BSD implementation (future)
```

- `<windows.h>` is included with `WIN32_LEAN_AND_MEAN` and `NOMINMAX`, only in `src/windows/*.cpp`, never in a header.
- The one place a GLFW header and an OS header meet is `src/glfw/glfw_native_<os>.cpp`, which reads the native window handles through `<GLFW/glfw3native.h>` (it needs `<windows.h>` on Windows). CMake compiles it for the GLFW backend on that OS only.
- Shared code never contains `#ifdef _WIN32`. Use the platform macros from `<teserra/core/config.hpp>` only inside `engine/platform/` (and, rarely, core).

## v1 Linux readiness

A non-blocking Linux CI job builds and tests `core`, `ecs` and the RHI null backend from iteration 9. It catches compiler differences (GCC/Clang), missing includes, and accidental Windows API use in portable modules. The platform module itself is not built on Linux until the port starts.

## New platform port checklist

Use this list when adding Linux (or any platform). If a step requires touching code outside `engine/platform/` and CMake, the abstraction has leaked: fix the abstraction first.

1. **CMake:** add the platform branch in `engine/platform/CMakeLists.txt`; add configure/build/test presets (`linux-gcc-debug`, `linux-clang-debug`).
2. **OS services:** implement `src/<os>/file_system_<os>.cpp` (`executableDirectory`, `userDataDirectory` per platform conventions, e.g. XDG), `crash_handler_<os>.cpp` (`installCrashHandler`, [Crash capture](#crash-capture)) and `thread_<os>.cpp` (`setCurrentThreadName`).
3. **Window backend:** build the GLFW backend; verify OpenGL 4.5 core context creation; verify `NativeWindowHandle` kinds (X11 and Wayland).
4. **Input:** verify key table and physical key mapping; text input events; content scale on HiDPI displays; gamepads (fill a `GamepadSnapshot` per slot at every poll for `GamepadTracker`).
5. **Dynamic libraries:** implement `openLibrary`, `findSymbol` and `closeLibrary` in `src/<os>/dynamic_library_<os>.cpp` (`LoadLibraryW` on Windows, `dlopen` on Linux).
6. **Config:** confirm `TESERRA_PLATFORM_*` macros in `config.hpp`.
7. **Dependencies:** confirm all vcpkg ports build on the platform (glfw3 system dependencies documented).
8. **CI:** make the platform job blocking; add GPU tests if a software rasterizer is available.
9. **Docs:** update build instructions, supported platforms table in README, this checklist with lessons learned.
10. **Release:** add platform artifacts to the release workflow.

### Lessons of the Linux port (#127)

The port is done for v0.2 ([ADR-0026](../adr/0026-linux-support-targets.md)): steps 1–4 and 6–9 above (#280–#284), step 5 with `DynamicLibrary` (#134); step 10 waits for the v0.2 release (#287).


Before the port, the non-blocking `linux-portable` CI job (#68) built only `TESERRA_PORTABLE_ONLY` with GCC and Clang on `ubuntu-latest`, warnings as errors: `core`, `ecs`, `rhi` + null backend, and the portable part of `platform` (no OS services, no window backend). Since #283, three blocking `linux` jobs build and test everything (build-and-ci.md), and `linux-portable` keeps the build without a window system. What the portable job found:

- **`std::mt19937::result_type` is 64 bits on Linux** (`uint_fast32_t`), 32 on Windows. Storing `random() % n` in a `u32` compiles on MSVC and fails `-Wconversion` on GCC; cast explicitly.
- **GCC's `-Wshadow` flags a constructor parameter named like the member it initializes** (`Scene(Device& device) : device(device)`), which MSVC and Clang accept. Name the parameter differently.
- **GCC does not evaluate `consteval` calls in a discarded `if constexpr` branch,** where MSVC and Clang do. Log calls removed by `TESERRA_LOG_LEVEL_MIN` sat in such a branch, so on GCC their `std::format_string` check never ran and a wrong format string compiled (the compile-fail test `core.log.removed_call_format_string_is_checked` caught it). Nor does a lambda help: since P2564 (GCC 14+), a lambda whose body fails a `consteval` check becomes `consteval` itself instead of failing, an error only if it is called. The check now runs behind a plain `if (false)` in the branch that is taken, compiled in the caller's own function but never executed.
- **Clang found nothing** that MSVC and clang-tidy had not. The runner had GCC 15.2 and Clang 21.1 (November 2026); the job uses whatever `ubuntu-latest` ships.
- **Already portable:** `config.hpp`'s `TESERRA_PLATFORM_LINUX`, `assert.cpp`'s `SIGTRAP` debug break and `/proc/self/status` debugger check, the vcpkg toolchain file, and the GCC/Clang warning flags.
- **OS services on Linux** (step 2, #280): `src/posix/file_system_posix.cpp`. `executableDirectory()` reads the `/proc/self/exe` link, and `userDataDirectory()` follows the XDG Base Directory spec: `$XDG_DATA_HOME`, or `$HOME/.local/share` when it is unset, empty or relative (the spec says to ignore a relative value). Neither needs an OS header: `std::filesystem` and `std::getenv` do it. The portable build now includes the OS services wherever the OS has them, so the Linux job runs the file-system tests (`posix/file_system_posix_test.cpp` covers the XDG rules); only the window backend is left out. The one test that needs a `Platform` moved to `platform_test.cpp`.
- **GLFW on Linux** (steps 3, 4 and 7, #281): `src/glfw/glfw_native_linux.cpp` returns `Kind::X11` or `Kind::Wayland` handles, whichever GLFW picked at `glfwInit()` (it prefers Wayland when `WAYLAND_DISPLAY` is set). vcpkg's `glfw3` builds both backends (its `wayland` feature, enabled on Linux in `vcpkg.json` and the game template). On Ubuntu it needs `libxinerama-dev libxcursor-dev xorg-dev libglu1-mesa-dev pkg-config` for X11, and `libwayland-dev libxkbcommon-dev wayland-protocols extra-cmake-modules` for Wayland. Checked on Ubuntu 26.04 with GCC 15 and Clang 21: every platform test passes on X11 (Xvfb) and on Wayland (Weston), including an OpenGL 4.5 core context on Mesa llvmpipe (GLX on X11, EGL on Wayland). What it taught:
  - **`glXGetProcAddress` returns an address for any name,** so "an unknown function gives nullptr" holds only on Windows and EGL. `OpenGlContext::getProcAddress()` no longer promises it; availability comes from the GL version and extensions, as glad decides.
  - **A resize arrives later on X11 and Wayland.** Windows reports it during `setSize()`; X11 and Wayland report it when the server answers, so code (and tests) must not expect the `WindowResized` in the very next poll.
  - **`<X11/Xlib.h>` defines `None`, `Bool` and `Status`,** so the file that includes it names no engine identifier spelled like them (an empty handle is value-initialized instead of `Kind::None`).
  - **GLFW 3.4 crashes in `glfwInit()` on a compositor without a seat** (it reads the `wl_seat` without checking it). A headless Weston has none; a desktop session always has one, so tests use Weston's X11 backend inside Xvfb, which has a seat.
  - **libdecor loads its GTK plugin into the process** for window decorations on Wayland (GNOME); it works, and without a plugin GLFW falls back to no decorations. Without `XDG_RUNTIME_DIR`, libwayland prints an error while GLFW probes for Wayland, then GLFW uses X11.
- **The whole build on Linux** (step 7, #282): every module, the OpenGL backend, `teserra_shaderc`, the examples and the tests build with GCC 15 and Clang 21 with warnings as errors (`ci-linux-gcc`, `ci-linux-clang`), and all 681 tests pass on Mesa llvmpipe under Xvfb, GPU tests, snapshots and example smoke runs included. The code needed no platform `#ifdef`; what the compilers found was:
  - **libstdc++'s `std::stable_sort` allocates a buffer for any size,** where MSVC's does not for small ranges. The sprite pass sorted tilemap chunks with it, so every Linux frame allocated once (the steady-state allocation test caught it); an unstable sort keyed on (layer, index) keeps the same order without allocating. Iteration 8 had found the same about pass ordering.
  - **GCC's `-Wsign-conversion` and `-Wshadow` flag more than MSVC's `/W4`:** an `int` loop index into a `std::array`, `{GL_ENUM, ...}` lists that deduce `int` where `GLenum` is meant, and lambda parameters named like a local (`app`). Test code with designated initializers needs default member initializers on the structs it leaves out (`-Wmissing-field-initializers`), so the Tiled structs got them.
- **Compiler minimums come from the API's style** (#283): GCC 13 and 14.2, Ubuntu 24.04's GCCs, cannot brace-initialize a struct with a C-array member that has a default member initializer (`GraphicsPipelineDesc::colorBlend`, `RenderPassDesc::colorAttachments`), so even `createGraphicsPipeline({})` fails; GCC 14.3 fixed it. Only CI on the older LTS found it, since the dev container had GCC 15. Changing the headers would have changed how games write those structs, so the minimum is GCC 14.3 or Clang 18, and 24.04 uses its Clang.

## Anti-patterns specific to this layer

- Exposing `GLFWwindow*`, `HWND` or GLFW key codes in a public header (use `NativeWindowHandle` and engine enums).
- Calling the windowing library from the renderer or the RHI (the RHI receives `platform::Window&` / `OpenGlContext&` only).
- Wrapping portable standard facilities "for consistency" (`teserra::Mutex` around `std::mutex`) without a concrete reason.
