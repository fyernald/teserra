#pragma once

// The application object: owns the engine services and runs the main loop (docs/architecture/
// public-api.md#application-lifecycle, docs/architecture/overview.md#frame-flow-v1).

#include <teserra/assets/achievements_file.hpp>
#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/presence_file.hpp>
#include <teserra/audio/audio_engine.hpp>
#include <teserra/core/config.hpp>
#include <teserra/core/console.hpp>
#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/engine/display_settings.hpp>
#include <teserra/platform/crash_bundle.hpp>
#include <teserra/platform/event.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/platform/fixed_step_accumulator.hpp>
#include <teserra/platform/frame_timer.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/input_actions.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/platform.hpp>
#include <teserra/platform/replay.hpp>
#include <teserra/platform/services.hpp>
#include <teserra/platform/window.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/chunk_mesh_cache.hpp>
#include <teserra/renderer/debug_pass.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/renderer/sprite_pass.hpp>
#include <teserra/rhi/command_list.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/handles.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/localization.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/state_hash.hpp>
#include <teserra/scene/ui_theme.hpp>
#if TESERRA_WITH_DEBUG_UI
#include <teserra/debug_ui/asset_list.hpp>
#include <teserra/debug_ui/audio_window.hpp>
#include <teserra/debug_ui/behavior_tree_window.hpp>
#include <teserra/debug_ui/console_window.hpp>
#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/debug_ui/input_window.hpp>
#include <teserra/debug_ui/jobs_window.hpp>
#include <teserra/debug_ui/log_console.hpp>
#include <teserra/debug_ui/physics_window.hpp>
#include <teserra/debug_ui/profiler_window.hpp>
#include <teserra/debug_ui/services_window.hpp>
#include <teserra/debug_ui/state_machine_window.hpp>
#include <teserra/debug_ui/ui_contrast_window.hpp>
#endif

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#if TESERRA_WITH_DEBUG_UI
namespace teserra::debugui {
class ImGuiPass;
} // namespace teserra::debugui
#endif

namespace teserra::scene {
struct UiScreen;
}

namespace teserra::engine {

/// The program's arguments, as main() receives them: `.args = {argc, argv}`.
struct CommandLine {
    /// How many arguments there are, the program's name included.
    int argc = 0;
    /// The arguments, as main() gets them.
    const char* const* argv = nullptr;
};

/// The in-game debug UI (App::debugUi()): Dear ImGui windows over the game, such as the frame stats, opened
/// and closed with a key. Builds without TESERRA_WITH_DEBUG_UI ignore it, so a game's AppConfig builds
/// either way.
struct DebugUiSettings {
    /// false: no debug UI, and the toggle key goes to the game like any other.
    bool enabled = true;
    /// Opens and closes the debug UI; the game never sees it, nor the text it types. Key::Unknown leaves
    /// only App::setDebugUiOpen().
    platform::Key toggleKey = platform::Key::GraveAccent;
    /// Whether the debug UI is open from the first frame.
    bool startOpen = false;
};

/// The App's audio engine (App::audio()).
struct AudioSettings {
    /// false: the engine mixes offline and nothing is heard, as without a sound device, but silently.
    bool enabled = true;
    /// The mix's sample rate and channels (audio::AudioEngineConfig).
    u32 sampleRate = 48'000;
    /// The channels of the mix.
    u32 channels = 2;
    /// Voices that can play at once.
    u32 maxVoices = 32;
};

/// Platform services (docs/architecture/platform-abstraction.md#platform-services, ADR-0046): the stores and
/// clients behind App::services().
struct ServicesSettings {
    /// Whether to start Steam when its library (platform::steamLibraryFileName()) is next to the executable.
    /// Without the library the game runs without Steam and nothing is logged unless `steamAppId` is set.
    bool steam = true;
    /// The game's Steam app id: set as the process's `SteamAppId` before Steam starts, so a development build
    /// started outside Steam needs no steam_appid.txt. Harmless in a build the Steam client started, which
    /// has the same id; 0 leaves it to the client.
    u32 steamAppId = 0;
    /// The game's application id on Discord's developer portal: when set, the App adds Discord's rich
    /// presence (platform::makeDiscordServices()), which shows App::services().setPresence() in Discord while
    /// Discord runs and does nothing while it does not. Empty adds nothing.
    std::string discordApplicationId{};
    /// Whether game time stops while a service's overlay is open, as Valve asks of games: the active scene's
    /// Time advances by 0 and no fixed step runs, while the frames are still drawn under the overlay. The
    /// keys held when it opens are released.
    bool pauseOnOverlay = true;
    /// The game's achievements file, such as "assets://game.tachieve" (assets::AchievementsFile): read at
    /// start, listed in the debug UI's Services window, and its unlock rules applied once a frame after the
    /// updates, so an achievement unlocks when its stat reaches its value. A file that cannot be read or used
    /// is logged and ignored. Empty reads nothing.
    std::string achievementsFile{};
    /// How much larger the UI is on a handheld (a service's deviceKind() is SteamDeck): the App puts it into
    /// every scene's UiSettings::deviceScale while the game runs there, so text read on a monitor reads on a
    /// 7-inch screen held closer. The player's own UI size multiplies it. 1 turns it off.
    f32 handheldUiScale = 1.5F;
    /// The game's rich presence as data, such as "assets://game.tpresence" (assets::PresenceFile): read at
    /// start, filled from App::presence() and sent to the services once a frame after the updates, when a
    /// value changed. "elapsed" counts from the start of the run. A file that cannot be read or used is
    /// logged and ignored. Empty reads nothing; the game then calls services().setPresence() itself.
    std::string presenceFile{};
};

/// Asset hot reload (docs/architecture/assets.md#hot-reload): the App calls assets().reloadChanged() every
/// `interval`, so an asset file edited while the game runs shows up in about twice that.
struct HotReloadSettings {
    /// On in debug builds of the game; `--hot-reload` turns it on in any build.
    bool enabled = TESERRA_DEBUG_BUILD != 0;
    /// How often the files of the loaded assets are checked.
    std::chrono::nanoseconds interval = std::chrono::milliseconds{250};
};

/// A mount point of App::mounts(): virtual paths "<scheme>://..." refer to files under `directory`, or to the
/// entries of the pack file that `directory` names.
struct AssetMount {
    /// The scheme the mount point answers to, without "://".
    std::string scheme;
    /// A directory, or a pack file when it ends in ".tpak" (ADR-0035). A relative path is relative to the
    /// executable's directory, not to the working directory.
    std::string directory;
};

/// Whether players can change a game's files (AppConfig::mods, ADR-0035).
enum class ModPolicy : u8 {
    Disabled, ///< The game reads `assets://` only from what it ships; loose files next to it are never read.
    Enabled,  ///< `<executable dir>/mods` is mounted over `assets://`, if it exists.
};

/// The shortest scene transition, in seconds (ADR-0037): a fade out and back in is one flash over the whole
/// picture, so no transition is shorter than a third of a second and transitions stay within three flashes a
/// second. It is not a setting: App::transitionTo() lengthens a shorter one.
inline constexpr f32 kMinTransitionSeconds = 1.0F / 3.0F;

/// How a scene change fades (App::transitionTo()).
struct SceneTransition {
    /// All of it: the first half fades to `color`, the second half fades back. Less than
    /// kMinTransitionSeconds is lengthened to it.
    f32 seconds = 0.5F;
    /// The color the screen fades to, linear.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How the color covers the picture: a fade, a wipe, an iris, a dissolve or the shape of `picture`.
    scene::FadeShape shape = scene::FadeShape::Fade;
    /// Where the edge of a wipe moves, x to the right and y up.
    Vec2 direction{1.0F, 0.0F};
    /// The point an iris closes on, such as the player: {0, 0} is the top-left corner of the picture and
    /// {1, 1} its bottom-right one.
    Vec2 center{0.5F};
    /// How soft the edge of any shape but a fade is, 0 (sharp) to 1.
    f32 softness = 0.1F;
    /// For FadeShape::Picture: a grayscale texture stretched over the screen, where black is covered first
    /// and white last, then uncovered in the same order. The transition keeps it. A fade instead if it is not
    /// loaded when transitionTo() is called.
    assets::Asset<renderer::Texture> picture{};
    /// A scene to show while assets load in the background (assets::AssetRegistry::loadAsync()): the picture
    /// fades to it, it stays until nothing is loading, and the picture fades to the next scene, each fade as
    /// long as `seconds`. Skipped when nothing is loading once the picture is covered. One of scenes(), and
    /// not the next scene (asserted); null for none.
    scene::Scene* loadingScreen = nullptr;
    /// How long the loading screen stays at least once it is not covered any more, so it does not flicker by.
    f32 minLoadingSeconds = 0.5F;
};

/// Settings of an App. The engine flags in `args` override the matching fields:
///   --frames N        maxFrames = N (exit after N frames, e.g. for smoke runs)
///   --hidden-window   windowVisible = false
///   --fullscreen      windowMode = platform::WindowMode::Fullscreen
///   --set name=value  runs `name value` on the console before the first frame (any number of them)
///   --record FILE     recordReplay = FILE (writes the run's input to FILE when run() ends)
///   --replay FILE     playReplay = FILE (plays that run's input back: the seed, the frame lengths and the
///   input
///                     come from the file, and the real keyboard, mouse and gamepad are ignored)
///   --seed N          seed = N (repeats a run: each scene's Random resource starts from it)
///   --frame-time MS   frameTime = MS milliseconds (every frame lasts that long, e.g. to test slow frames)
///   --debug-ui        debugUi.startOpen = true
///   --no-audio        audio.enabled = false
///   --workers N       workerThreads = N (0 runs every job on the main thread)
/// Other arguments are left to the game.
struct AppConfig {
    /// The window title.
    std::string title = "Teserra";
    /// Window size in screen coordinates.
    UVec2 windowSize{1280, 720};
    /// Whether the user can resize the window.
    bool resizable = true;
    /// False creates a hidden window, for tests and tools.
    bool windowVisible = true;
    /// The seed of the run (docs/architecture/ecs.md#determinism): each scene's `Random` resource is seeded
    /// with it when the scene first runs. Without one the seed comes from the clock, and the App logs it, so
    /// a run can be repeated with `--seed`.
    std::optional<u64> seed = std::nullopt;
    /// Whether the console runs cheat commands and variables (#624): on in debug builds, off in release ones.
    bool cheats = TESERRA_DEBUG_BUILD != 0;
    /// Writes a replay of the run (platform::Replay: the seed, each frame's length, its input events and the
    /// state hashes of App::stateHasher()) to this file when run() ends (#605). Empty records nothing.
    std::string recordReplay = {};
    /// Plays the replay in this file: its seed replaces `seed`, each frame has the recorded length and the
    /// recorded input instead of the real one, and the run ends after the last frame. Each frame's state is
    /// compared with the recorded hashes; the first that differs is logged and kept in App::replayDrift().
    /// Initialization fails if the file is not a replay. Empty plays nothing.
    std::string playReplay = {};
    /// How the window starts: windowed, or fullscreen on a monitor. App::window().setMode() changes it later.
    platform::WindowMode windowMode = platform::WindowMode::Windowed;
    /// The monitor and video mode of a fullscreen start (platform::WindowModeOptions).
    platform::WindowModeOptions windowModeOptions{};
    /// Wait for the display's vertical blank when presenting (rhi::PresentMode::Fifo), which paces the
    /// loop; false presents at once (Immediate).
    bool vsync = true;
    /// The GPU backend of the App's device. It must be compiled in (TESERRA_RHI_OPENGL, ...), or
    /// initialization fails. std::nullopt runs without a device: the window gets no graphics context and
    /// nothing is rendered or presented, e.g. for tests and tools.
    std::optional<rhi::Backend> backend = rhi::Backend::OpenGL;
    /// The size of the scene renderer's main target and how it is presented (renderer.md#render-targets):
    /// e.g. `.sceneTarget = {.resolution = {320, 180}}` renders pixel art at 320x180 and scales it by whole
    /// factors to the window, letterboxed. The default matches the window.
    renderer::SceneTargetConfig sceneTarget{};
    /// The scene renderer's sprite pass: pixel art wants `.filter = rhi::Filter::Nearest`.
    renderer::SpritePassConfig spritePass{};
    /// Length of one fixedUpdate step.
    std::chrono::nanoseconds fixedStep = platform::FixedStepAccumulator::kDefaultStep;
    /// Fixed steps run at most per frame; the rest are dropped after a stall.
    u32 maxFixedStepsPerFrame = platform::FixedStepAccumulator::kDefaultMaxStepsPerFrame;
    /// Number of frames after which run() returns; 0 runs until quit() or the window closes.
    u64 maxFrames = 0;
    /// Makes every frame last this long, whatever the clock says: game time, fixed steps, held actions and
    /// a recorded replay all see it. For tests that run a game as a slow machine would (`--frame-time 220`
    /// for frames of 220 ms), and repeatable runs. A replay that plays keeps its own frame lengths.
    std::optional<std::chrono::nanoseconds> frameTime = std::nullopt;
    /// While the window has no image to render into (minimized), the App is paused: each frame waits up to
    /// this long for window events instead of spinning, handles them (closing and quit() still work), and
    /// runs nothing else: no fixed steps, updates, scene phases or rendering, and scene Time stands still.
    /// The frame after it gets an image back resumes with at most this much time to catch up.
    std::chrono::nanoseconds minimizedEventWait = std::chrono::milliseconds{100};
    /// Worker threads of App::jobs() (docs/architecture/threading.md). std::nullopt: hardware threads - 1. 0
    /// runs every job on the main thread, as the engine did before the job system.
    std::optional<u32> workerThreads{};
    /// The in-game debug UI.
    DebugUiSettings debugUi{};
    /// The audio engine.
    AudioSettings audio{};
    /// Asset hot reload.
    HotReloadSettings hotReload{};
    /// How long a frame may spend on finishing assets loaded in the background
    /// (assets::AssetRegistry::finishLoads()); one that is ready to finish is finished in any case. While a
    /// replay is recorded or played, each frame waits for all of them instead, so both runs see an asset on
    /// the same frame. With `workerThreads` 0 the main thread reads the files too.
    std::chrono::nanoseconds assetLoadBudget = std::chrono::milliseconds{2};
    /// The stores and clients behind App::services(), and whether their overlay pauses the game.
    ServicesSettings services{};
    /// Mount points of App::mounts() (docs/architecture/assets.md#mount-points-and-files). Unless listed
    /// here, "assets" is mounted to the pack `<executable dir>/assets.tpak` if there is one and to the
    /// directory `<executable dir>/assets` otherwise, and "engine" the same way (`engine.tpak`, `engine`), so
    /// an exported game reads its packs and a development build its folders; the default directories may be
    /// missing. Initialization fails if a listed directory or pack does not exist (or the pack is damaged),
    /// or a scheme is invalid or listed twice.
    std::vector<AssetMount> mounts{};
    /// The name of the game's folder in the user's data directory (`%APPDATA%\<name>` on Windows,
    /// `$XDG_DATA_HOME/<name>` or `~/.local/share/<name>` on Linux), mounted writable as "user://" for saves
    /// and settings (docs/architecture/assets.md#save-data). Empty mounts nothing, so a game that saves
    /// nothing creates no folder. The folder is created if it does not exist. A "user" entry in `mounts`
    /// replaces it (tests and tools point it at a temporary directory). If the folder cannot be created, a
    /// warning is logged and the game runs without "user://": loading finds no save and saving fails.
    std::string userDataName{};
    /// Whether players can replace and add files of `assets://` by copying them into `<executable dir>/mods`
    /// (docs/architecture/assets.md#mods). A file there replaces the file of the same path and a new path
    /// adds one; no code is loaded. `engine://` is never modded. A folder that does not exist changes
    /// nothing.
    ModPolicy mods = ModPolicy::Disabled;
    /// Writes a report into "user://crashes" when the process crashes, a minidump on Windows and a backtrace
    /// on Linux (platform::installCrashHandler, docs/architecture/platform-abstraction.md#crash-capture).
    /// Needs a "user" mount (userDataName); without one nothing is installed and no folder is created. The
    /// handler is process-wide: a second App only changes where reports go. Failing to install it logs a
    /// warning.
    bool crashReports = true;
    /// With crashReports, writes the run's input beside the crash session as it goes, a frame before the
    /// frame runs (platform::CrashReplayWriter), so the bundle of a crash holds "replay.trpl", which
    /// `--replay` plays up to the frame that crashed (docs/architecture/ecs.md#determinism). Off by default:
    /// it writes to disk every frame, and it keeps what the player typed.
    bool crashReplay = false;
    /// The log file the App writes beside the console output, so a tester has a log to attach; relative
    /// to the executable's directory unless absolute, empty for none. The App sets up the log only if
    /// nothing has called log::configure() before it (log::isConfigured()). A file that cannot be opened
    /// logs a warning and does not fail initialization.
    std::string logFile = "teserra.log";
    /// A file of the player's display settings, such as "user://display.json" (#615; needs a "user" mount,
    /// AppConfig::userDataName). A readable one is applied before the window is created: its window mode,
    /// monitor, video mode, window size and vsync replace `windowMode`, `windowModeOptions`, `windowSize` and
    /// `vsync` (the `--fullscreen` flag still wins). A missing or corrupt file leaves the config as it is.
    /// Empty reads and writes nothing.
    std::string displaySettingsFile{};
    /// With `displaySettingsFile`: saves App::displaySettings() into it when run() ends, so what the player
    /// chose, a toggle of fullscreen or a resized window, is there at the next start.
    bool saveDisplaySettingsOnExit = true;
    /// A script the console runs before the first frame, one command or variable per line, such as
    /// "assets://autoexec.cfg" (#677). A missing file is skipped, a line that fails is logged with its
    /// number. Empty runs nothing. The `exec` command runs any other file the same way.
    std::string autoexecFile{};
    /// A file of the player's saved console variables, such as "user://console.cfg" (needs a "user" mount):
    /// the variables flagged `{.saved = true}` are written into it when run() ends and run from it at the
    /// next start, after `autoexecFile` and before the `--set` flags, which win over both. Empty reads and
    /// writes nothing.
    std::string consoleConfigFile{};
    /// Language tables the App loads at start (docs/architecture/ecs.md#localization, #689), such as
    /// "assets://lang/en.tlang": each is a JSON file of one language, read through the mounts. A file that
    /// cannot be read or is not a language table is logged and skipped.
    std::vector<std::string> languageFiles{};
    /// The language in use at the start, such as "en" or "fr"; empty takes `fallbackLanguage`. The console
    /// variable `game.language` (flagged saved, so `consoleConfigFile` keeps the player's choice) switches it
    /// while the game runs.
    std::string language{};
    /// The language a missing key falls back to.
    std::string fallbackLanguage = "en";
    /// The program's arguments: the App reads its own options from them (see above) and leaves the rest to
    /// the game.
    CommandLine args{};
};

/// Where the App draws the active scene and whether the game gets the input (#1020): the whole window, as a
/// game runs, or a texture that a tool such as the editor shows in a part of the window, with the scene seen
/// through the tool's own camera if it likes.
struct GameView {
    /// Pixels of the texture that the scene is drawn into in place of the window (App::gameViewTarget());
    /// zero draws into the window. The scene's cameras, its UI and the mouse take the texture for the window.
    UVec2 size{0U};
    /// Where the tool shows the texture in the window, in window coordinates (those of the mouse): the game's
    /// mouse is measured from its top-left corner, and its size is the window size the game's UI sees. An
    /// empty one is the window's top-left corner and the texture's size.
    Rect shownAt{};
    /// Whether the keyboard, the mouse and gamepads reach the game: false while a tool uses them, and the
    /// keys and buttons the game saw held are let go. App::windowInput() has them either way.
    bool input = true;
    /// A view of the tool that replaces the drawn scene's cameras, which stay as the game set them
    /// (scene::RenderExtraction::toolView).
    std::optional<scene::ToolView> camera{};
    /// The scene drawn into the texture (#1022), which the App's scene list or the tool keeps alive: null is
    /// the active scene, a game shown in a part of a tool's window. Another scene is the one a tool edits or
    /// plays while the active scene is the tool's own window (the editor's): the active scene then gets the
    /// whole window, its input (App::windowInput()) and its size, and only its UI is drawn, over the window
    /// where the tool shows the texture; the scene named here gets the game's input, the texture's size, its
    /// own fixed steps and the console's `time.scale` and `render.lighting`.
    scene::Scene* scene = nullptr;
    /// Whether the systems of a `scene` that is not the active one run. While false (a tool edits it) its
    /// time stands still and only its PreUpdate, PostUpdate, Extract and Last phases run, so its UI and
    /// transforms follow what the tool changes and its game does not move; its Startup runs the first frame
    /// it runs.
    bool running = true;
    /// Whether a frame of that `scene` takes one fixed step of real time, however long the frame of the tool
    /// was: for a tool that runs a paused game one frame at a time (#1024), so each one moves its physics.
    bool singleStep = false;
};

class App;

/// Where a played replay first left its recording (App::replayDrift(), #605).
struct ReplayDrift {
    /// The frame, counted from 0.
    u64 frame = 0;
    /// The first component or resource whose state hash differs, as StateHasher::names() calls it.
    std::string state{};
};

/// What the game does each frame outside a scene's systems, e.g. in examples without scenes. Every callback
/// is optional.
struct AppCallbacks {
    /// A playtest bot (#605): called at the start of each frame, before the frame's events are processed,
    /// to add input events of its own to `input` (keys, mouse, gamepads) from what it reads of the game
    /// through `app`. They reach App::input(), the actions and the scenes as a player's do, and a recorded
    /// replay keeps them. Not called while a replay plays, whose recorded input takes the place of all input.
    std::function<void(App& app, std::vector<platform::Event>& input)> bot{};
    /// Called for every event of the frame, after App::input() has processed it.
    std::function<void(App& app, const platform::Event& event)> onEvent{};
    /// Called zero or more times per frame, once per fixed step of `stepSeconds`.
    std::function<void(App& app, f32 stepSeconds)> fixedUpdate{};
    /// Called once per frame with the frame's real time.
    std::function<void(App& app, f32 deltaSeconds)> update{};
    /// Records the frame's GPU work, after update(); the App submits it and presents App::backbuffer().
    /// Not called while the window has no image (minimized). Without it, the App renders the active scene
    /// (what its Extract phase put in its scene::RenderExtraction), or clears the image to black without one.
    std::function<void(App& app, rhi::CommandList& commands)> render{};
    /// Called when the window is asked to close (its close button, Alt+F4), after onEvent(). Returning false
    /// keeps the App running, so a program can ask about unsaved work first and call App::quit() itself.
    /// Without it, a close request quits.
    std::function<bool(App& app)> onCloseRequest{};
};

/// Owns the platform, the window and the per-frame services, and runs the main loop. Not a singleton:
/// several Apps can exist (with platforms that allow it, such as a test platform). Created, run and
/// destroyed on the main thread.
///
///     int main(int argc, char** argv) {
///         engine::App app{{.title = "Game", .args = {argc, argv}}};
///         return app.run({.update = [](engine::App& app, f32 deltaSeconds) { ... }});
///     }
///
/// Construction creates the services in dependency order; destruction releases them in reverse. A
/// failure is logged and stored (initError()), and run() then returns 1: the engine does not throw.
class App {
public:
    /// Creates the platform of the window backend selected in CMake.
    explicit App(AppConfig config);
    /// Uses `platform`, e.g. a test platform with a ManualClock. If `platform` is null, initialization
    /// fails.
    App(AppConfig config, std::unique_ptr<platform::Platform> platform);
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;
    App(App&&) = delete;
    App& operator=(App&&) = delete;

    /// Runs frames until quit(), a close request or maxFrames:
    /// events -> fixedUpdate x N -> update -> render -> submit and present. With the debug UI open, its
    /// frame starts after the events and its windows are drawn over the frame's image after render. While the
    /// window is minimized, frames only wait for and handle events (AppConfig::minimizedEventWait). Returns
    /// the exit code given to quit() (0 by default), or 1 at once if initialization failed.
    [[nodiscard]] int run(const AppCallbacks& callbacks = {});

    /// Runs frames like run(callbacks), with `scene` active from the first frame. `scene` must come from
    /// scenes() (asserted). Each frame runs the active scene's phases, with the callbacks next to them:
    /// frame boundary (scene switch; Startup the first time a scene runs) -> events -> PreUpdate ->
    /// FixedUpdate and fixedUpdate x N -> Update -> update -> PostUpdate -> Extract -> render -> Last.
    /// The active scene's Time resource advances every frame before PreUpdate, and its platform::Input
    /// resource (inserted the first frame) is set to input() after the events. Before Extract, its
    /// scene::RenderExtraction gets the size of the scene target (the swapchain's with a render callback) and
    /// the renderer; without a render callback, the App renders what extraction produced with renderer().
    /// Switches requested with scenes().switchTo() take effect at the next frame boundary.
    [[nodiscard]] int run(scene::Scene& scene, const AppCallbacks& callbacks = {});

    /// Changes to `scene` with a fade (#752): the picture fades to the color, `scene` becomes the active one
    /// in the middle (at a frame boundary, as scenes().switchTo()), and the picture fades back in. It counts
    /// real time, so a paused game still fades. A transition shorter than kMinTransitionSeconds lasts that
    /// long, so the engine's fades never flash faster than three times a second (ADR-0037). Returns false,
    /// doing nothing, while another transition runs or when `scene` is not one of scenes() (asserted). Only
    /// while run() runs.
    bool transitionTo(scene::Scene& scene, const SceneTransition& transition = {});
    /// Whether a transition runs.
    [[nodiscard]] bool isTransitioning() const noexcept { return m_transition.target != nullptr; }
    /// Whether a transition shows its loading screen and waits, not covered by a fade.
    [[nodiscard]] bool isShowingLoadingScreen() const noexcept {
        return m_transition.target != nullptr && m_transition.stage == TransitionStage::Loading;
    }

    /// Ends run() after the current frame, which returns `exitCode`; the last call wins. A close
    /// request (unless AppCallbacks::onCloseRequest returns false) or reaching maxFrames calls quit(0) unless
    /// the game already quit.
    void quit(int exitCode = 0) noexcept;
    /// Whether quit() was called or the window was asked to close.
    [[nodiscard]] bool isQuitting() const noexcept { return m_quitting; }

    /// Frames run() has completed so far.
    [[nodiscard]] u64 frameCount() const noexcept { return m_frameCount; }

    /// Whether initialization succeeded.
    [[nodiscard]] bool isInitialized() const noexcept { return !m_initError.has_value(); }
    /// Why initialization failed, or nullptr.
    [[nodiscard]] const Error* initError() const noexcept { return m_initError ? &*m_initError : nullptr; }

    /// The configuration after the command line was applied.
    [[nodiscard]] const AppConfig& config() const noexcept { return m_config; }

    // Services; initialization must have succeeded (asserted).
    /// The platform: clock, file system, window system.
    [[nodiscard]] platform::Platform& platform();
    /// The window; initialization must have succeeded.
    [[nodiscard]] platform::Window& window();
    /// The mount points that asset paths ("assets://...") resolve through.
    [[nodiscard]] assets::MountTable& mounts();
    /// The assets, read through mounts(). Loaders: assets::ImageLoader (ImageData), and with a device the
    /// renderer's (renderer::Texture, renderer::Shader). Assets nothing refers to are unloaded at the end of
    /// each frame. Every Asset<T> must be gone before the App is destroyed (asserted).
    [[nodiscard]] assets::AssetRegistry& assets();
    /// The audio engine: the default sound device, or offline output without one (logged once as a warning)
    /// or with AppConfig::audio.enabled false, so a game runs the same on a machine without sound. Every
    /// scene's world has it as the audio::Audio resource, for systems. The App calls its update() each frame.
    [[nodiscard]] audio::AudioEngine& audio();
    /// The job system: AppConfig::workerThreads worker threads that parallelFor() and submit() hand work to,
    /// from the main thread or from jobs (docs/architecture/threading.md). Created first, so every other
    /// service may use it. The active scene's schedule runs its parallel() systems with it, and systems reach
    /// it as SystemContext::jobs().
    [[nodiscard]] JobSystem& jobs();
    /// The embedded default font (engine::defaultFontBytes()), which texts without a font of their own draw
    /// with (every scene's world has it as the scene::DefaultFont resource); a null asset without a device.
    [[nodiscard]] const assets::Asset<renderer::Font>& defaultFont() const noexcept { return m_defaultFont; }
    /// The GPU device; AppConfig::backend must not be std::nullopt (asserted).
    [[nodiscard]] rhi::Device& device();
    /// The renderer that draws scenes when there is no render callback, with AppConfig::sceneTarget, its
    /// sprite pass and its debug pass. Created during initialization with the device; if it cannot be
    /// created, initialization fails. Games create the render targets of cameras with it. Needs a device
    /// (asserted).
    [[nodiscard]] renderer::Renderer& renderer();
    /// The swapchain image of the current frame, to render into during AppCallbacks::render; a null handle
    /// outside it.
    [[nodiscard]] rhi::TextureHandle backbuffer() const noexcept { return m_backbuffer; }
    /// The keyboard, mouse and gamepad state of the current frame, as the game sees it: nothing while
    /// GameView::input is false, and the mouse measured from GameView::shownAt.
    [[nodiscard]] const platform::Input& input() const noexcept { return m_input; }
    /// The keyboard, mouse and gamepad state of the current frame in the whole window, whatever the game
    /// sees: what a tool reads. The events the debug UI takes are not in it either.
    [[nodiscard]] const platform::Input& windowInput() const noexcept { return m_windowInput; }
    /// Draws the active scene, or GameView::scene, into a texture in place of the window, and gives the game
    /// the input or not, from the next frame (#1020). The default GameView draws into the window, as a game
    /// runs. A scene that the game renders itself (AppCallbacks::render) is still drawn into the window.
    void setGameView(const GameView& view);
    /// Where the active scene is drawn and whether the game gets the input.
    [[nodiscard]] const GameView& gameView() const noexcept { return m_gameView; }
    /// The render target that the game view's scene is drawn into while GameView::size is not zero, for a
    /// tool to show (a SpriteRenderer::renderTarget on a UI rect of its window); null while the scene is
    /// drawn into the window. A new size gives a new target, made by setGameView() itself, so it can be shown
    /// in the frame the size changed.
    [[nodiscard]] renderer::RenderTargetHandle gameViewTarget() const noexcept { return m_gameViewTarget; }
    /// The console (#624): the engine's own commands and variables (`quit`, `time.scale`, ...) are in it, and
    /// a game adds its own before run(). With the debug UI, the Console window types into it; `--set
    /// name=value` on the command line runs on it before the first frame.
    [[nodiscard]] Console& console() noexcept { return m_console; }
    /// Turns vsync on or off while the game runs (#615): the swapchain's present mode changes from the next
    /// present. Without a device the setting is only remembered. The console's `render.vsync` is the same.
    void setVsync(bool enabled);
    /// Whether the App presents with vsync (the swapchain's mode, or AppConfig::vsync without a device).
    [[nodiscard]] bool vsync() const noexcept;
    /// How the game is shown now (#615): the window's mode and monitor, vsync, the size the window has when
    /// it is windowed (the last one, while it is fullscreen), and the video mode last asked for. A window
    /// mode set straight on App::window() with a video mode is not known to the App: the video mode stays
    /// 0 x 0 (the monitor's own) unless it came through applyDisplaySettings() or the file.
    [[nodiscard]] DisplaySettings displaySettings() const;
    /// Applies `settings` while the game runs: vsync, then the window mode with its monitor and video mode,
    /// and for a windowed window its size (0 x 0 keeps the size). A monitor that does not exist is left out
    /// with a warning.
    void applyDisplaySettings(const DisplaySettings& settings);
    /// Saves displaySettings() to AppConfig::displaySettingsFile. Fails without a file, or when it cannot be
    /// written (a missing "user" mount, a full disk).
    [[nodiscard]] Result<void> saveDisplaySettings() const;
    /// How a scene target of a fixed resolution is fitted into the window while the game runs (#615): whole
    /// factors, the largest scale that fits, filling with a crop, or stretched (renderer::StretchMode). It
    /// changes from the next frame; without a device it is only remembered for the renderer. The console's
    /// `render.stretch` (integer, fit, fill or stretch) is the same.
    void setStretchMode(renderer::StretchMode mode);
    /// The mode in use: the renderer's, or AppConfig::sceneTarget's without a device.
    [[nodiscard]] renderer::StretchMode stretchMode() const noexcept;
    /// The player's settings for the engine's effects (#637): the share of camera shake and sprite flashes
    /// and whether the lens effects run. Every scene gets a copy each frame; the console's `access.*`
    /// variables change them.
    [[nodiscard]] scene::AccessibilitySettings& accessibility() noexcept { return m_accessibility; }
    /// The UI theme of every scene (ADR-0044, docs/architecture/ecs.md#ui-themes): each frame, before the
    /// scene runs, it is copied into the scene's UiThemeSettings, so assigning another theme restyles every
    /// widget with a UiStyle.
    ///
    ///     app.uiTheme() = app.assets().load<scene::UiTheme>("assets://ui/dark.tuitheme");
    ///
    /// None by default, so only a game that chooses a theme is styled. The engine's own theme is loaded at
    /// start (scene::kDefaultUiThemePath): `app.uiTheme() = app.defaultUiTheme();` uses it as it is, and a
    /// theme file of the game can extend it.
    [[nodiscard]] assets::Asset<scene::UiTheme>& uiTheme() noexcept { return m_uiTheme; }
    /// The engine's own UI theme (scene::kDefaultUiThemePath), loaded at start.
    [[nodiscard]] const assets::Asset<scene::UiTheme>& defaultUiTheme() const noexcept {
        return m_defaultUiTheme;
    }
    /// The seed of this run: AppConfig::seed, or the one taken from the clock. Games derive their own streams
    /// from it with `Random{app.seed()}.stream(id)`.
    [[nodiscard]] u64 seed() const noexcept { return m_seed; }
    /// What the state hash of each frame covers (#605): StateHasher::builtIn() to start with. Add the game's
    /// own simulation components and resources before run(). With AppConfig::recordReplay the hashes of the
    /// active scene at the end of each frame's PostUpdate go into the replay; with AppConfig::playReplay they
    /// are compared with the recorded ones.
    [[nodiscard]] scene::StateHasher& stateHasher() noexcept { return m_stateHasher; }
    /// Where a played replay first left its recording: the frame (from 0) and the name of the first
    /// component or resource whose hash differs. Nothing while it repeats, or when the replay has no hashes
    /// or hashes other state.
    [[nodiscard]] const std::optional<ReplayDrift>& replayDrift() const noexcept { return m_replayDrift; }
    /// The game's input actions (#620): define and bind them before run(), and read them in the callbacks.
    /// The App updates them each frame after the events, and gives each scene a copy as a resource.
    [[nodiscard]] platform::InputActions& actions() noexcept { return m_actions; }
    /// The game's input actions, for reading.
    [[nodiscard]] const platform::InputActions& actions() const noexcept { return m_actions; }
    /// The timer that measures the frames.
    [[nodiscard]] const platform::FrameTimer& frameTimer() const noexcept { return m_frameTimer; }
    /// What the App's sprite pass drew in the last frame: sprites, batches, draw calls, lights and the UI's
    /// sprites, as the debug UI's Renderer window shows them. nullptr without the App's scene renderer (a
    /// game that renders with its own callback, or no device).
    [[nodiscard]] const renderer::SpritePassStats* spriteStats() const noexcept {
        return m_spritePass != nullptr ? &m_spritePass->stats() : nullptr;
    }
    /// The accumulator that decides how many fixed steps run each frame.
    [[nodiscard]] const platform::FixedStepAccumulator& fixedStep() const noexcept { return m_fixedStep; }
    /// Whether the last frame was paused because the window had no image (minimized).
    [[nodiscard]] bool isPaused() const noexcept { return m_paused; }
    /// The stores and clients the game talks to (ADR-0046): Steam when AppConfig::services starts it, and any
    /// the game adds with `services().add()`. With none, every call does nothing. Each scene gets it as a
    /// platform::GameServices resource. The App updates it once a frame, before the frame's events.
    [[nodiscard]] platform::ServiceSet& services() noexcept { return m_services; }
    /// The picture of button action `id` on the player's controller, for a prompt such as "Press [glyph] to
    /// jump": the glyph a service draws (platform::promptGlyph(), Steam Input's PNG) loaded as a texture, the
    /// same asset for the same picture. A null asset while the player is on the keyboard and mouse, for an
    /// action without a gamepad source, without a service that draws glyphs or a device, and when the file
    /// does not load; a prompt then shows platform::InputActions::prompt()'s text.
    [[nodiscard]] assets::Asset<renderer::Texture> promptGlyph(const platform::InputActions& actions,
                                                               platform::ActionId id);
    /// What the services reported this frame (an overlay that opened, a service that went offline).
    [[nodiscard]] std::span<const platform::ServiceEvent> serviceEvents() const noexcept {
        return m_serviceEvents;
    }
    /// Whether game time stands still because a service's overlay is open (ServicesSettings::pauseOnOverlay).
    /// While a replay plays, the overlay is the one of the recorded run.
    [[nodiscard]] bool isOverlayPaused() const noexcept { return m_overlayPaused; }
    /// The values the presence file's fields name (ServicesSettings::presenceFile): `presence().set("level",
    /// 3)` shows in every service with a presence once the frame's updates are done. Scenes reach it as
    /// platform::GameServices::presence.
    [[nodiscard]] platform::PresenceValues& presence() noexcept { return m_presenceValues; }
    /// The game's achievements and stats (ServicesSettings::achievementsFile); empty without a file.
    [[nodiscard]] const assets::AchievementsFile& achievements() const noexcept { return m_achievements; }

    /// The scenes of this App and the active one. Available before initialization too, so that a game can
    /// build its scenes first.
    [[nodiscard]] scene::SceneManager& scenes() noexcept { return m_scenes; }
    /// The components that scene files the App reads again while the game runs may hold (#671):
    /// SceneSchema::builtIn(), and a game adds its own with `sceneSchema().add<T>()` before it loads a scene.
    [[nodiscard]] scene::SceneSchema& sceneSchema() noexcept { return m_sceneSchema; }
    /// The translations of the game (AppConfig::languageFiles). Every scene's LocalizationContext points at
    /// it, so a LocalizedText shows its key in the language in use and again when the language changes:
    /// `game.language` in the console, or `localizer().setLanguage("fr")`. Main thread.
    [[nodiscard]] scene::Localizer& localizer() noexcept { return m_localizer; }
    /// Keeps the entities of `scene` that were read from the scene file at `path` (`load` is what readScene()
    /// returned for them) up to date with the file: when hot reload (AppConfig::hotReload) loads the file
    /// again, the entities are read again with reloadScene(). Without hot reload nothing changes. The prefab
    /// instances of every scene are refreshed whenever a prefab file changed, whether a scene is watched or
    /// not. Main thread.
    void watchSceneFile(scene::Scene& scene, std::string path, scene::SceneLoad load);
    /// The scenes, for reading.
    [[nodiscard]] const scene::SceneManager& scenes() const noexcept { return m_scenes; }

#if TESERRA_WITH_DEBUG_UI
    /// The debug UI; AppConfig::debugUi.enabled must be true (asserted). Games add windows of their own with
    /// addWindow(); the App adds "Stats" (frame times, fixed steps, the active scene, sizes). While it is
    /// open, ImGui:: calls work in the frame's events, the active scene's phases from PreUpdate to Extract,
    /// and the callbacks (not render); its windows are drawn after them. While it is closed, frames run no
    /// ImGui at all. Mouse buttons and wheel over its windows, and keys and text while one of its text fields
    /// has focus, do not reach input() or AppCallbacks::onEvent (releases always do).
    [[nodiscard]] debugui::DebugUi& debugUi();
    [[nodiscard]] bool isDebugUiOpen() const noexcept { return m_debugUiOpen; }
    /// Opens or closes the debug UI, as its toggle key does; from the next frame if a frame is underway.
    /// Nothing happens if it is disabled.
    void setDebugUiOpen(bool open);
    /// The debug UI's log console (its "Log" window): every message logged since the App was initialized,
    /// up to the last 2000. The debug UI must be enabled (asserted).
    [[nodiscard]] debugui::LogConsole& logConsole();
    /// The selection of the debug UI's "Entities" and "Inspector" windows: the entities of every scene, and
    /// the selected one's components.
    [[nodiscard]] debugui::EntityInspector& entityInspector() noexcept { return m_entityInspector; }
#endif

private:
    void start(Result<std::unique_ptr<platform::Platform>> platform);
    // The engine's own commands and variables of the console, and the `--set name=value` flags.
    void registerConsole();
    void loadDisplaySettingsFile();
    // Starts Steam if AppConfig::services asks for it and its library is there; before the window and the
    // device, so that its overlay can hook the device.
    void startServices();
    // Updates the services and handles what they report; called once a frame after the events.
    void updateServices();
    // Reads ServicesSettings::achievementsFile through the mounts.
    void loadAchievements();
    // Reads ServicesSettings::presenceFile through the mounts.
    void loadPresence();
    // Sends the presence file filled with the presence values when one changed since the last time.
    void updatePresence();
    // Asks the services for an on-screen keyboard next to the text field `field`, which just took the focus,
    // when the player is on a controller or a Steam Deck.
    void showOnScreenKeyboard(ecs::World& world, ecs::Entity field, const scene::UiScreen& screen);
    Result<void> loadReplay();
    void playReplayFrame(std::chrono::nanoseconds& now);
    void saveReplay();
    // Hashes the active scene's state at the end of the frame's simulation, for the replay being recorded
    // and against the one being played.
    void hashFrameState(scene::Scene* active);
    void runConsoleFlags();
    // AppConfig::languageFiles into m_localizer, remembering each file's stamp.
    void loadLanguages();
    // Reads again the language files whose stamp changed (#847), for hot reload.
    void reloadLanguages();
    // After the registry reloaded files: scene files that changed are read again, and prefab instances whose
    // prefab changed are made again.
    void refreshReloadedScenes();
    // The scripts of the console at startup: AppConfig::autoexecFile, then consoleConfigFile.
    void runConsoleFiles();
    // `exec`: the lines of the file at `path` run on the console.
    ConsoleResult execConsoleFile(std::string_view path);
    void saveConsoleConfig() const;
    Result<void> initialize(Result<std::unique_ptr<platform::Platform>> platform);
    // Mounts AppConfig::mounts and the defaults (packs or directories) on the platform's file system, and the
    // mods folder over assets:// when AppConfig::mods allows it.
    Result<void> mountAssets();
    // Creates m_renderer with its sprite and debug passes on the device.
    Result<void> createRenderer();
    /// What a scene's UI remembers of the input from frame to frame: one for the game, one for a tool's
    /// window.
    struct UiInputMemory {
        /// Which ways the left stick pointed last frame, so the UI's focus moves once per push.
        struct StickDirections {
            bool left = false;  ///< pointed left
            bool up = false;    ///< pointed up
            bool right = false; ///< pointed right
            bool down = false;  ///< pointed down
        };
        /// The left stick last frame.
        StickDirections stickWas{};
        /// Seconds until a held editing key repeats: backspace, delete, left, right, home and end.
        std::array<f32, 6> keyRepeat{};
    };
    /// What the App hands a scene for a frame: the input it reads, the size it is drawn at and the size of
    /// the window it takes for its own.
    struct SceneFrame {
        const platform::Input* input = nullptr; ///< what it reads of the keyboard, mouse and gamepads
        UVec2 outputSize{0U};                   ///< pixels it is drawn at
        UVec2 windowSize{0U};                   ///< the window it takes for its own, in window coordinates
        UiInputMemory* ui = nullptr;            ///< what its UI remembers of the input
        /// Whether it is the active scene, which a transition fades and whose text fields open the on-screen
        /// keyboard.
        bool active = true;
    };
    // Gives `scene` the App's resources for the frame (input, sizes, settings, services, the UI's screen).
    void prepareScene(scene::Scene& scene, const SceneFrame& frame);
    // Menu input for the UI from `input`: arrows, d-pad and left stick edges, Enter and South.
    void fillUiNavigation(scene::UiScreen& screen, const platform::Input& input, UiInputMemory& memory);
    // The keyboard's editing of the frame for a focused UiTextInput (#714): typed text, the editing keys with
    // repeat while held, and the clipboard.
    void fillUiTextEdit(scene::UiScreen& screen, const platform::Input& input, UiInputMemory& memory);
    // One frame of the main loop: beginFrame(), the poll, finishFrame().
    void runFrame(const AppCallbacks& callbacks);
    // The frame boundary (scene switch, Startup) and a fresh input state and event queue.
    void beginFrame();
    /// Counts the transition of transitionTo() on, and switches scenes at its middle.
    void updateTransition(f32 seconds);
    // Handles the frame's events, updates, renders and ends the frame; nothing if no frame is open.
    void finishFrame(const AppCallbacks& callbacks);
    void advanceOfflineMix();
    void updateAndRender(const AppCallbacks& callbacks);
    // The platform's live-resize handler: finishes the frame whose poll is underway and begins the next.
    void liveResizeFrame(const AppCallbacks& callbacks);
    void render(const AppCallbacks& callbacks, scene::Scene* active);
    // Whether the window has no image to render into: a device with a swapchain of zero size.
    [[nodiscard]] bool hasNoImage() const noexcept;
    // Whether the active scene is drawn into the game view's texture this frame.
    [[nodiscard]] bool drawsGameView(const AppCallbacks& callbacks) const noexcept;
    // GameView::scene while it is drawn this frame and is not the active scene, or null.
    [[nodiscard]] scene::Scene* viewScene(const AppCallbacks& callbacks,
                                          const scene::Scene* active) const noexcept;
    // The size the game takes for its output: the game view's, or the window's.
    [[nodiscard]] UVec2 gameOutputSize(const AppCallbacks& callbacks) const noexcept;
    // The swapchain's size, or zero without one.
    [[nodiscard]] UVec2 windowOutputSize() const noexcept;
    // Where the game view shows in the window; empty while the scene is drawn into the window.
    [[nodiscard]] Rect gameViewShownAt() const noexcept;
    // Gives `event` to the game's input, with the mouse measured from the game view, while the game has the
    // input.
    void processGameEvent(const platform::Event& event);
    // The game view's target, created at its size if it has none; nullptr if it cannot be.
    [[nodiscard]] const renderer::FrameTarget* updateGameViewTarget();
#if TESERRA_WITH_DEBUG_UI
    // Whether `event` is the debug UI's (its toggle key, or input its windows use), so the game does not
    // see it. Feeds it to the debug UI while open.
    [[nodiscard]] bool debugUiTakes(const platform::Event& event);
    // Starts the debug UI's frame if it is open.
    void beginDebugUiFrame();
    // Draws its windows and ends its frame, if one was started.
    void endDebugUiFrame();
    // Draws the debug UI's frame over `output`, if this frame built one.
    void renderDebugUi(const renderer::FrameTarget& output, rhi::CommandList& commands);
    void drawStatsWindow();
    void drawRendererWindow();
    void drawDisplayWindow();
#endif

    AppConfig m_config;
    std::optional<Error> m_initError;
    // Where the crash session of this run is written (AppConfig::crashReports); empty without one.
    std::filesystem::path m_crashDirectory;
    // Before every other service, so it is destroyed last: no job runs across frames, but services may
    // hand work to it while they are destroyed.
    std::unique_ptr<JobSystem> m_jobs;
    // Whether the active scene runs its waves of parallel() systems in parallel (the Jobs window's checkbox).
    bool m_parallelSystems = true;
#if TESERRA_WITH_PROFILER
    // The profiler frame each recent device frame was recorded in, by device frame number modulo the size:
    // GPU timings come back a few frames later and are added to that frame.
    std::array<u64, 16> m_profilerFrameOfDeviceFrame{};
    // Adds the GPU timings the device has finished to their profiler frames.
    void collectGpuTimings();
#endif
    // Services in dependency order: members are destroyed in reverse, the device before the window
    // before the platform.
    std::unique_ptr<platform::Platform> m_platform;
    // Reads through the platform's file system, so it is destroyed before the platform.
    std::optional<assets::MountTable> m_mounts;
    // Started before the window and the device and shut down after them (Steam's overlay hooks the device).
    platform::ServiceSet m_services;
    std::vector<platform::ServiceEvent> m_serviceEvents;
    bool m_overlayActive = false; // a service's overlay is open, or was in the frame a replay plays
    bool m_overlayOpened = false; // it opened this frame
    bool m_overlayPaused = false;
    assets::AchievementsFile m_achievements;
    std::optional<assets::PresenceFile> m_presenceFile;
    platform::PresenceValues m_presenceValues;
    std::optional<u64> m_presenceSent; // the revision of the values last sent
    i64 m_presenceStart = 0;           // when the run started, in seconds since the Unix epoch
    // The text field the on-screen keyboard was last asked for, so that it is asked once per focus.
    ecs::Entity m_keyboardField{};
    std::unique_ptr<platform::Window> m_window;
    std::unique_ptr<rhi::Device> m_device;
    // After the device: assets hold GPU objects of it. Before the scenes, whose components hold assets.
    std::optional<assets::AssetRegistry> m_assets;
    // The embedded default font (with a device), released before the assets.
    assets::Asset<renderer::Font> m_defaultFont;
    // After the assets, so it is destroyed first: no voice plays once the frame loop is gone. Voices share
    // their clips' samples, so the order is not needed for memory safety.
    std::unique_ptr<audio::AudioEngine> m_audio;
    // Each frame's samples of the offline mix, read and dropped so that voices end without a sound device.
    std::vector<f32> m_offlineMix;
    // The most of the offline mix one frame reads: a longer stall skips ahead, as a device would.
    static constexpr f32 kMaxOfflineMixSeconds = 0.25F;
    // After the device, so it is destroyed before it.
    std::unique_ptr<renderer::Renderer> m_renderer;
    // The meshes of tilemap chunks of the active scene, built during its Extract; after the device.
    std::unique_ptr<renderer::ChunkMeshCache> m_chunkMeshes;
    // The pools of GPU particle emitters, made when the active scene is rendered and the sprite pass draws
    // GPU particles (m_drawsGpuParticles); after the device.
    std::unique_ptr<renderer::GpuParticlePoolCache> m_gpuParticlePools;
    bool m_drawsGpuParticles = false;
    // After the device: scenes are destroyed first, so GPU resources they hold go before the device.
    scene::SceneManager m_scenes;
    rhi::TextureHandle m_backbuffer;
    platform::Input m_input;       // what the game sees (GameView)
    platform::Input m_windowInput; // the whole window's
    GameView m_gameView;
    renderer::RenderTargetHandle m_gameViewTarget;
    u64 m_seed = 1;
    std::optional<platform::ReplayRecorder> m_recorder;
    // The run's input, written as it goes for a crash bundle (AppConfig::crashReplay).
    std::optional<platform::CrashReplayWriter> m_crashReplay;
    std::optional<platform::ReplayPlayer> m_player;
    std::chrono::nanoseconds m_replayClock{0};   // the time of the replayed frame
    std::chrono::nanoseconds m_lastTick{0};      // the time of the previous frame, for the length of the next
    std::vector<platform::Event> m_replayEvents; // reused: the events of a replayed frame
    const platform::ReplayFrame* m_replayedFrame = nullptr; // the frame played this frame
    scene::StateHasher m_stateHasher = scene::StateHasher::builtIn();
    std::vector<u64> m_frameHashes;      // reused: the state hashes of this frame
    std::optional<bool> m_compareHashes; // whether the played replay hashes what stateHasher() does
    std::optional<ReplayDrift> m_replayDrift;
    std::vector<platform::Event> m_botEvents; // reused: the events a playtest bot adds to a frame
    Console m_console;
    scene::SceneSchema m_sceneSchema = scene::SceneSchema::builtIn();
    scene::Localizer m_localizer;
    std::string m_consoleLanguage; // the `game.language` variable, applied when it changes
    std::string m_appliedLanguage;
    struct WatchedSceneFile {
        scene::Scene* scene = nullptr;
        std::string path;
        assets::Asset<scene::SceneFile> asset;
        u32 version = 0;
        scene::SceneLoad load;
    };
    std::vector<WatchedSceneFile> m_watchedSceneFiles;
    u32 m_execDepth = 0; // exec inside a script, bounded
    scene::AccessibilitySettings m_accessibility;
    assets::Asset<scene::UiTheme> m_uiTheme;
    // The engine's own theme, kept loaded so a theme that extends it, and defaultUiTheme(), find it.
    assets::Asset<scene::UiTheme> m_defaultUiTheme;
    enum class TransitionStage : u8 {
        ToLoading, // the fade to the loading screen
        Loading,   // the loading screen, until the assets are loaded
        ToTarget,  // the fade to the next scene
    };
    struct TransitionState {
        scene::Scene* target = nullptr;
        TransitionStage stage = TransitionStage::ToTarget;
        f32 elapsed = 0.0F; // in the stage
        SceneTransition options{};
        bool switched = false;
    };
    TransitionState m_transition;
    bool m_loggedShortTransition = false; // a transition lengthened to kMinTransitionSeconds, logged once
    f32 m_consoleTimeScale = 1.0F; // the `time.scale` variable, applied to the active scene when it changes
    f32 m_appliedTimeScale = 1.0F;
    bool m_consoleVsync = true;        // the `render.vsync` variable, applied when it changes
    bool m_vsync = true;               // what the App last set, for a run without a swapchain
    std::string m_consoleStretch;      // the `render.stretch` variable, applied when it changes
    UVec2 m_windowedSize{0U};          // the last size the window had while it was windowed
    platform::VideoMode m_videoMode{}; // the video mode last asked for, for displaySettings()
    bool m_consoleLighting =
        true; // the `render.lighting` variable, applied to the active scene when it changes
    bool m_appliedLighting = true;
    bool m_consolePost = true; // the `render.post` variable, put into the active scene's RenderExtraction
    // A console variable of a setting that also changes elsewhere, such as in a debug window: whichever side
    // changed it last wins.
    template <typename T>
    struct SyncedVariable {
        T value{};   // what the console reads and sets
        T applied{}; // the setting at the last sync()
        // The value to apply when the console changed it since the last sync(). Otherwise nothing, and the
        // variable takes `current`, the setting as it is now.
        [[nodiscard]] std::optional<T> sync(const T& current) {
            if (value != applied) {
                applied = value;
                return value;
            }
            value = applied = current;
            return std::nullopt;
        }
    };
    SyncedVariable<i32> m_consoleWorkers; // `jobs.threads`, App::jobs()' worker threads
#if TESERRA_WITH_PROFILER
    SyncedVariable<bool> m_consoleProfiler; // `debug.profiler`, whether the engine profiler records
#endif
    platform::InputActions m_actions;
    platform::EventQueue m_events;
    platform::FrameTimer m_frameTimer;
    // When updateAndRender() last checked the asset files for hot reload.
    std::chrono::nanoseconds m_lastReloadCheck{};
    // The language files that were read, in AppConfig::languageFiles' order, and the stamp each had then.
    struct LanguageFile {
        std::string path;
        platform::FileStamp stamp{};
    };
    std::vector<LanguageFile> m_languageFiles;
    // What the game's UI and a tool's window remember of the input (SceneFrame::ui).
    UiInputMemory m_gameUi{};
    UiInputMemory m_toolUi{};
    platform::FixedStepAccumulator m_fixedStep;
    // The fixed steps of GameView::scene, on its own time, while it is not the active scene.
    platform::FixedStepAccumulator m_viewFixedStep;
    u64 m_frameCount = 0;
    bool m_frameOpen = false; // between beginFrame() and finishFrame()
    bool m_paused = false;
    bool m_quitting = false;
    int m_exitCode = 0;
    // The sprite pass of m_renderer, for spriteStats() and the Renderer window; owned by m_renderer.
    const renderer::SpritePass* m_spritePass = nullptr;
#if TESERRA_WITH_DEBUG_UI
    // Frame times in milliseconds for the Stats window, a ring of the last kFrameTimeCount frames.
    static constexpr usize kFrameTimeCount = 120;
    std::unique_ptr<debugui::DebugUi> m_debugUi;
    std::unique_ptr<debugui::LogConsole> m_logConsole;
    debugui::EntityInspector m_entityInspector;
    debugui::AssetList m_assetList;
    debugui::InputWindow m_inputWindow;
    debugui::ServicesWindow m_servicesWindow;
    debugui::JobsWindow m_jobsWindow;
    debugui::ConsoleWindow m_consoleWindow;
    debugui::ProfilerWindow m_profilerWindow;
    debugui::StateMachineWindow m_stateMachineWindow;
    debugui::PhysicsWindow m_physicsWindow;
    debugui::AudioWindow m_audioWindow;
    debugui::BehaviorTreeWindow m_behaviorTreeWindow;
    debugui::UiContrastWindow m_uiContrastWindow;
    // The debug pass of m_renderer, for the Renderer window; owned by m_renderer.
    const renderer::DebugPass* m_debugPass = nullptr;
    // An overlay-only renderer that draws the debug UI over the frame, whoever drew the frame; after the
    // device, created the first time the debug UI is drawn.
    std::unique_ptr<renderer::Renderer> m_debugRenderer;
    debugui::ImGuiPass* m_imguiPass = nullptr; // owned by m_debugRenderer
    bool m_debugRendererFailed = false;
    bool m_debugUiOpen = false;
    bool m_debugUiBuilt = false;   // this frame's debug UI frame ended, with draw data to render
    bool m_dropToggleText = false; // the text of the toggle key, which follows its press
    std::array<f32, kFrameTimeCount> m_frameTimes{};
    usize m_frameTimeNext = 0;
    usize m_frameTimesRecorded = 0;
    u32 m_lastFixedSteps = 0;
    // The Display window's choices: the monitor a fullscreen mode covers (-1: the one the window is on) and
    // the video mode of exclusive fullscreen on it (-1: the monitor's current one).
    int m_displayMonitor = -1;
    int m_displayVideoMode = -1;
#endif
};

} // namespace teserra::engine
