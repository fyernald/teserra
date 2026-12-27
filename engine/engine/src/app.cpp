#include <teserra/engine/app.hpp>

#include <teserra/assets/gltf.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/assets/tiled.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/version.hpp>
#include <teserra/engine/default_font.hpp>
#include <teserra/platform/crash_bundle.hpp>
#include <teserra/platform/crash_handler.hpp>
#include <teserra/platform/discord_services.hpp>
#include <teserra/platform/steam_services.hpp>
#include <teserra/platform/system_info.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/debug_pass.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/sprite_pass.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>
#if TESERRA_HAS_RHI_OPENGL
#include <teserra/rhi_opengl/opengl_backend.hpp>
#endif
#if TESERRA_WITH_DEBUG_UI
#include <teserra/debug_ui/imgui_pass.hpp>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace teserra::engine {

namespace {

// The audio engine of `settings`: the default sound device, or offline output when audio is disabled or there
// is no device (a warning: the game runs without sound).
Result<std::unique_ptr<audio::AudioEngine>> createAudio(const AudioSettings& settings) {
    audio::AudioEngineConfig config{.output = audio::Output::Device,
                                    .sampleRate = settings.sampleRate,
                                    .channels = settings.channels,
                                    .maxVoices = settings.maxVoices};
    if (settings.enabled) {
        Result<std::unique_ptr<audio::AudioEngine>> device = audio::AudioEngine::create(config);
        if (device || device.error().code != ErrorCode::DeviceFailure) {
            return device;
        }
        TESERRA_LOG_WARN(LogCategory::Audio, "No sound: {}. The game runs without it.",
                         device.error().message);
    }
    config.output = audio::Output::Offline;
    return audio::AudioEngine::create(config);
}

// Applies the engine flags in config.args (see AppConfig) and leaves every other argument to the game.
Result<void> applyCommandLine(AppConfig& config) {
    const CommandLine& args = config.args;
    for (int i = 1; i < args.argc; ++i) {
        const std::string_view arg = args.argv[i];
        if (arg == "--hidden-window") {
            config.windowVisible = false;
        } else if (arg == "--fullscreen") {
            config.windowMode = platform::WindowMode::Fullscreen;
        } else if (arg == "--debug-ui") {
            config.debugUi.startOpen = true;
        } else if (arg == "--no-audio") {
            config.audio.enabled = false;
        } else if (arg == "--hot-reload") {
            config.hotReload.enabled = true;
        } else if (arg == "--record" || arg == "--replay") {
            if (i + 1 >= args.argc) {
                return fail(ErrorCode::InvalidArgument, Module::App, "{} needs a file name", arg);
            }
            (arg == "--record" ? config.recordReplay : config.playReplay) = args.argv[++i];
        } else if (arg == "--seed") {
            if (i + 1 >= args.argc) {
                return fail(ErrorCode::InvalidArgument, Module::App, "--seed needs a number");
            }
            const std::string_view number = args.argv[++i];
            u64 seed = 0;
            const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), seed);
            if (error != std::errc{} || end != number.data() + number.size()) {
                return fail(ErrorCode::InvalidArgument, Module::App, "--seed needs a whole number, got '{}'",
                            number);
            }
            config.seed = seed;
        } else if (arg == "--frames") {
            if (i + 1 >= args.argc) {
                return fail(ErrorCode::InvalidArgument, Module::App, "--frames needs a frame count");
            }
            const std::string_view count = args.argv[++i];
            u64 frames = 0;
            const auto [end, error] = std::from_chars(count.data(), count.data() + count.size(), frames);
            if (error != std::errc{} || end != count.data() + count.size() || frames == 0) {
                return fail(ErrorCode::InvalidArgument, Module::App,
                            "--frames needs a positive frame count, got '{}'", count);
            }
            config.maxFrames = frames;
        } else if (arg == "--frame-time") {
            if (i + 1 >= args.argc) {
                return fail(ErrorCode::InvalidArgument, Module::App, "--frame-time needs milliseconds");
            }
            const std::string_view number = args.argv[++i];
            u32 milliseconds = 0;
            const auto [end, error] =
                std::from_chars(number.data(), number.data() + number.size(), milliseconds);
            if (error != std::errc{} || end != number.data() + number.size() || milliseconds == 0) {
                return fail(ErrorCode::InvalidArgument, Module::App,
                            "--frame-time needs a positive number of milliseconds, got '{}'", number);
            }
            config.frameTime = std::chrono::milliseconds{milliseconds};
        } else if (arg == "--workers") {
            if (i + 1 >= args.argc) {
                return fail(ErrorCode::InvalidArgument, Module::App, "--workers needs a worker count");
            }
            const std::string_view count = args.argv[++i];
            u32 workers = 0;
            const auto [end, error] = std::from_chars(count.data(), count.data() + count.size(), workers);
            if (error != std::errc{} || end != count.data() + count.size()) {
                return fail(ErrorCode::InvalidArgument, Module::App,
                            "--workers needs a worker count (0 or more), got '{}'", count);
            }
            config.workerThreads = workers;
        }
    }
    return {};
}

// The RHI backends this build includes (CMake options TESERRA_RHI_*), for rhi::createDevice().
std::vector<rhi::BackendFactory> compiledBackends() {
    std::vector<rhi::BackendFactory> backends{rhi::null::backendFactory()};
#if TESERRA_HAS_RHI_OPENGL
    backends.push_back(rhi::opengl::backendFactory());
#endif
    return backends;
}

// The schemes mounted unless AppConfig::mounts lists them, each to `<executable dir>/<scheme>`.
constexpr std::array<std::string_view, 2> kDefaultMounts{"assets", "engine"};

// The scheme that mods replace files of, and the folder of the mods next to the executable.
constexpr std::string_view kModdedMount = "assets";
constexpr std::string_view kModsDirectory = "mods";

// The scheme of the user's data directory, mounted when AppConfig::userDataName is set.
constexpr std::string_view kUserMount = "user";

// Whether `directory` is absolute: it starts with a separator ("/srv/game", "\\server\share") or a drive
// letter ("C:/Games"). Anything else is relative to the executable's directory.
[[nodiscard]] bool isAbsoluteDirectory(std::string_view directory) noexcept {
    if (directory.empty()) {
        return false;
    }
    if (directory.front() == '/' || directory.front() == '\\') {
        return true;
    }
    const char drive = directory.front();
    return directory.size() >= 2 && directory[1] == ':' &&
           ((drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z'));
}

// Whether `path` names a pack file (ADR-0035): it ends in ".tpak", in either case.
[[nodiscard]] bool isPackPath(std::string_view path) noexcept {
    constexpr std::string_view kExtension = ".tpak";
    if (path.size() < kExtension.size()) {
        return false;
    }
    return std::ranges::equal(
        path.substr(path.size() - kExtension.size()), kExtension,
        [](char left, char right) { return std::tolower(static_cast<unsigned char>(left)) == right; });
}

// Mounts `scheme` to the pack or directory that AppConfig::mounts lists, which must exist.
Result<void> mountListed(assets::MountTable& mounts, std::string_view scheme, std::string_view path) {
    if (isPackPath(path)) {
        // Opening the pack reports a file that is missing.
        return mounts.mountPack(scheme, path);
    }
    TESERRA_TRY(mounts.mount(scheme, path));
    if (!mounts.fileSystem().exists(path)) {
        return fail(ErrorCode::NotFound, Module::App, "The directory '{}' mounted as '{}://' does not exist",
                    path, scheme);
    }
    return {};
}

// A path made from a UTF-8 std::string; read as is, it would be in the ANSI code page on Windows.
std::filesystem::path utf8Path(const std::string& path) {
    return std::filesystem::path{
        std::u8string_view{reinterpret_cast<const char8_t*>(path.data()), path.size()}};
}

// A path as UTF-8, for messages; path::string() would be in the ANSI code page on Windows.
std::string utf8String(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

// Sends the log to the console and to AppConfig::logFile, unless the game (or a test runner) configured it
// before the App. Without a log file the game still runs, so failures only warn. Returns the log file's path,
// empty if there is none or it is not the App's.
std::filesystem::path configureLog(const std::string& logFile, platform::FileSystem& fileSystem) {
    if (log::isConfigured()) {
        return {};
    }
    std::string path = logFile;
    if (!path.empty() && !isAbsoluteDirectory(path)) {
        Result<std::string> executableDirectory = fileSystem.executableDirectory();
        if (!executableDirectory) {
            static_cast<void>(log::configure({}));
            TESERRA_LOG_WARN(LogCategory::App, "No log file: {}", executableDirectory.error());
            return {};
        }
        path = *executableDirectory + '/' + path;
    }
    if (const Result<void> configured = log::configure({.filePath = utf8Path(path)}); !configured) {
        TESERRA_LOG_WARN(LogCategory::App, "No log file: {}", configured.error());
    }
    return path.empty() ? std::filesystem::path{} : utf8Path(path);
}

// What a report of this run says about it (docs/architecture/platform-abstraction.md#crash-bundles).
std::vector<platform::CrashSessionField> crashSessionFields(const AppConfig& config,
                                                            const rhi::Device* device) {
    std::vector<platform::CrashSessionField> fields{
        {"game", config.title},
        {"engine", std::string(versionString())},
        {"build", TESERRA_DEBUG_BUILD != 0 ? "Debug" : "Release"},
        {"machine", platform::describeSystem(platform::systemInfo())},
    };
    if (device != nullptr) {
        fields.push_back({"backend", std::string(rhi::backendName(device->backend()))});
        fields.push_back({"gpu", device->info().name});
        fields.push_back({"driver", device->info().driver});
    }
    return fields;
}

// Where a crash writes its report: the "crashes" folder of the user mount, with the facts of this run beside
// it. A game without a user:// has nowhere to put one, and a failure here leaves the game running without
// reports. The crash of an earlier run is made a bundle, and logged so that someone looks. Returns the
// folder, empty if nothing is installed.
std::filesystem::path startCrashReports(const AppConfig& config, const assets::MountTable& mounts,
                                        const std::filesystem::path& logFile) {
    const std::optional<std::string_view> user = mounts.directory(kUserMount);
    if (!user) {
        return {};
    }
    std::filesystem::path directory = utf8Path(std::string(*user) + "/crashes"); // not const: it is moved out
    if (const Result<void> installed = platform::installCrashHandler({.directory = directory}); !installed) {
        TESERRA_LOG_WARN(LogCategory::App, "No crash reports: {}", installed.error());
        return {};
    }
    if (const auto bundles = platform::bundleCrashReports({.directory = directory, .logFile = logFile})) {
        for (const platform::CrashBundle& bundle : *bundles) {
            TESERRA_LOG_WARN(LogCategory::App, "The game crashed in an earlier run: {}",
                             utf8String(bundle.directory));
        }
    }
    if (const Result<void> written =
            platform::writeCrashSession(directory, crashSessionFields(config, nullptr));
        !written) {
        TESERRA_LOG_WARN(LogCategory::App, "No crash session: {}", written.error());
    }
    return directory;
}

// The graphics context a window needs for `backend`.
platform::GraphicsApi graphicsApiFor(const std::optional<rhi::Backend>& backend) noexcept {
    return backend == rhi::Backend::OpenGL ? platform::GraphicsApi::OpenGL : platform::GraphicsApi::None;
}

} // namespace

App::App(AppConfig config)
    : m_config(std::move(config)),
      m_fixedStep(m_config.fixedStep, m_config.maxFixedStepsPerFrame),
      m_viewFixedStep(m_config.fixedStep, m_config.maxFixedStepsPerFrame) {
    start(platform::Platform::create());
}

App::App(AppConfig config, std::unique_ptr<platform::Platform> platform)
    : m_config(std::move(config)),
      m_fixedStep(m_config.fixedStep, m_config.maxFixedStepsPerFrame),
      m_viewFixedStep(m_config.fixedStep, m_config.maxFixedStepsPerFrame) {
    if (platform == nullptr) {
        start(fail(ErrorCode::InvalidArgument, Module::App, "No platform was given to the App"));
    } else {
        start(std::move(platform));
    }
}

App::~App() {
    // The run ended without crashing, so its facts and its input are not needed. The replay is closed first:
    // an open file may not be removed.
    m_crashReplay.reset();
    if (!m_crashDirectory.empty()) {
        platform::endCrashSession(m_crashDirectory);
    }
}

void App::start(Result<std::unique_ptr<platform::Platform>> platform) {
    if (Result<void> initialized = initialize(std::move(platform)); !initialized) {
        TESERRA_LOG_ERROR(LogCategory::App, "Cannot start '{}': {}", m_config.title, initialized.error());
        m_initError = std::move(initialized).error();
    }
}

Result<void> App::initialize(Result<std::unique_ptr<platform::Platform>> platform) {
    // The App owns the platform from here on, even if a later step fails.
    TESERRA_TRY_ASSIGN(m_platform, std::move(platform));
    // First, so a failed start is in the file.
    const std::filesystem::path logFile = configureLog(m_config.logFile, m_platform->fileSystem());
    TESERRA_TRY(applyCommandLine(m_config));
    if (!m_config.playReplay.empty()) {
        TESERRA_TRY(loadReplay()); // its seed replaces AppConfig::seed
    }
    if (m_config.seed) {
        m_seed = *m_config.seed;
        TESERRA_LOG_INFO(LogCategory::App, "Seed {}", m_seed);
    } else {
        // From the clock, so each run differs; logged, so a run can be repeated.
        m_seed = static_cast<u64>(std::chrono::system_clock::now().time_since_epoch().count()) ^
                 static_cast<u64>(m_platform->clock().now().count());
        TESERRA_LOG_INFO(LogCategory::App, "Seed {} (--seed {} repeats the run)", m_seed, m_seed);
    }
    registerConsole();
    if (!m_config.recordReplay.empty()) {
        m_recorder.emplace(platform::ReplayHeader{
            .seed = m_seed, .game = m_config.title, .engine = std::string(versionString())});
        TESERRA_LOG_INFO(LogCategory::App, "Recording a replay to '{}'", m_config.recordReplay);
    }
    TESERRA_LOG_INFO(LogCategory::App, "Machine: {}", platform::describeSystem(platform::systemInfo()));
    TESERRA_TRY(mountAssets());
    loadLanguages();
    if (m_config.crashReports) {
        // Before the workers start: on Linux only the installing thread gets the alternate signal stack.
        // mountAssets() made the table.
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        m_crashDirectory = startCrashReports(m_config, *m_mounts, logFile);
    }
    if (m_config.crashReplay && !m_crashDirectory.empty()) {
        Result<platform::CrashReplayWriter> replay = platform::CrashReplayWriter::open(
            m_crashDirectory,
            {.seed = m_seed, .game = m_config.title, .engine = std::string(versionString())});
        if (replay) {
            m_crashReplay.emplace(std::move(*replay));
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "No crash replay: {}", replay.error());
        }
    }
    m_jobs = std::make_unique<JobSystem>(JobSystemConfig{.workerThreads = m_config.workerThreads});
    TESERRA_LOG_DEBUG(LogCategory::App, "Job system: {} worker threads", m_jobs->workerCount());
    m_consoleWorkers.value = m_consoleWorkers.applied = static_cast<i32>(m_jobs->workerCount());

    loadDisplaySettingsFile();
    startServices();
    loadAchievements();
    loadPresence();
    m_windowedSize = m_config.windowSize;
    m_videoMode = m_config.windowModeOptions.videoMode;

    TESERRA_TRY_ASSIGN(m_window, m_platform->createWindow({
                                     .title = m_config.title,
                                     .size = m_config.windowSize,
                                     .resizable = m_config.resizable,
                                     .visible = m_config.windowVisible,
                                     .graphicsApi = graphicsApiFor(m_config.backend),
                                     .mode = m_config.windowMode,
                                     .modeOptions = m_config.windowModeOptions,
                                 }));

    if (m_config.backend) {
        const rhi::DeviceDesc desc{
            .backend = *m_config.backend,
            .swapchain = {.presentMode =
                              m_config.vsync ? rhi::PresentMode::Fifo : rhi::PresentMode::Immediate},
        };
        TESERRA_TRY_ASSIGN(m_device, rhi::createDevice(desc, m_window.get(), compiledBackends()));
        if (!m_crashDirectory.empty()) {
            // The GPU is known now: the session says it, too.
            if (const Result<void> written = platform::writeCrashSession(
                    m_crashDirectory, crashSessionFields(m_config, m_device.get()));
                !written) {
                TESERRA_LOG_WARN(LogCategory::App, "No crash session: {}", written.error());
            }
        }
    }

    // mountAssets() made the table.
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    const assets::MountTable& mounts = *m_mounts;
    m_assets.emplace(
        assets::AssetRegistryConfig{.mounts = &mounts, .loadingThread = m_config.workerThreads != 0U});
    assets::AssetRegistry& registry = *m_assets; // checked right after emplace(), unlike after a TESERRA_TRY
    registry.registerLoader<assets::ImageData>(std::make_unique<assets::ImageLoader>());
    registry.registerLoader<assets::TiledMap>(std::make_unique<assets::TiledMapLoader>());
    registry.registerLoader<assets::GltfModel>(std::make_unique<assets::GltfModelLoader>());
    scene::registerSceneAssetLoaders(registry);
    scene::registerUiThemeLoader(registry);
    m_defaultUiTheme = scene::loadDefaultUiTheme(registry);
    if (m_device) {
        TESERRA_TRY(renderer::registerAssetLoaders(registry, *m_device));
        TESERRA_TRY(createRenderer());
        // The embedded default font, which texts without a font of their own draw with (ADR-0031).
        rhi::Device& device = *m_device;
        m_defaultFont = registry.load<renderer::Font>(
            "engine://fonts/default.tfont", [&registry, &device]() -> Result<renderer::Font> {
                TESERRA_TRY_ASSIGN(renderer::FontData data, renderer::FontData::read(defaultFontBytes()));
                return renderer::Font::create(registry, device, std::move(data),
                                              "engine://fonts/default.tfont");
            });
    }
    audio::registerAssetLoaders(registry);
    TESERRA_TRY_ASSIGN(m_audio, createAudio(m_config.audio));
    if (m_audio->output() == audio::Output::Offline) {
        m_offlineMix.reserve(
            static_cast<usize>(kMaxOfflineMixSeconds * static_cast<f32>(m_audio->sampleRate())) *
            m_audio->channels());
    }

#if TESERRA_WITH_DEBUG_UI
    if (m_config.debugUi.enabled) {
        TESERRA_TRY_ASSIGN(m_debugUi, debugui::DebugUi::create({.contentScale = m_window->contentScale().x}));
        m_debugUi->addWindow("Stats", [this] { drawStatsWindow(); });
        m_logConsole = std::make_unique<debugui::LogConsole>();
        m_consoleWindow.followLog(&m_logConsole->buffer());
        m_debugUi->addWindow("Log", [this] { m_logConsole->draw(); }, /*open=*/false);
        m_debugUi->addWindow("Console", [this] { m_consoleWindow.draw(m_console); }, /*open=*/false);
        m_debugUi->addWindow(
            "Entities", [this] { m_entityInspector.drawEntityList(m_scenes); }, /*open=*/false);
        m_debugUi->addWindow(
            "Inspector", [this] { m_entityInspector.drawInspector(m_scenes); }, /*open=*/false);
        m_debugUi->addWindow(
            "State machines", [this] { m_stateMachineWindow.draw(m_scenes, &m_entityInspector); },
            /*open=*/false);
        m_debugUi->addWindow(
            "Behavior trees", [this] { m_behaviorTreeWindow.draw(m_scenes, &m_entityInspector); },
            /*open=*/false);
        m_debugUi->addWindow(
            "UI contrast", [this] { m_uiContrastWindow.draw(m_scenes, &m_entityInspector); },
            /*open=*/false);
        m_debugUi->addWindow("Physics", [this] { m_physicsWindow.draw(m_scenes); }, /*open=*/false);
        m_debugUi->addWindow("Input", [this] { m_inputWindow.draw(m_actions); }, /*open=*/false);
        m_debugUi->addWindow(
            "Services", [this] { m_servicesWindow.draw(m_services, m_achievements); }, /*open=*/false);
        m_debugUi->addWindow("Assets", [this] { m_assetList.draw(*m_assets); }, /*open=*/false);
        m_debugUi->addWindow("Audio", [this] { m_audioWindow.draw(*m_audio); }, /*open=*/false);
        m_debugUi->addWindow("Renderer", [this] { drawRendererWindow(); }, /*open=*/false);
        m_debugUi->addWindow("Display", [this] { drawDisplayWindow(); }, /*open=*/false);
        m_debugUi->addWindow(
            "Jobs", [this] { m_jobsWindow.draw(*m_jobs, &m_parallelSystems); }, /*open=*/false);
        m_debugUi->addWindow(
            "Profiler", [this] { m_profilerWindow.draw(Profiler::instance()); }, /*open=*/false);
        setDebugUiOpen(m_config.debugUi.startOpen);
    }
#endif
    return {};
}

Result<void> App::loadReplay() {
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes,
                       m_platform->fileSystem().readFile(m_config.playReplay));
    TESERRA_TRY_ASSIGN(platform::Replay replay, platform::parseReplay(bytes));
    TESERRA_LOG_INFO(LogCategory::App, "Playing the replay '{}': {} frames of '{}' ({}), seed {}",
                     m_config.playReplay, replay.frames.size(), replay.header.game, replay.header.engine,
                     replay.header.seed);
    if (replay.header.engine != versionString()) {
        TESERRA_LOG_WARN(LogCategory::App,
                         "The replay was recorded with engine {}, this is {}: it may not repeat",
                         replay.header.engine, versionString());
    }
    m_config.seed = replay.header.seed;
    m_player.emplace(std::move(replay));
    return {};
}

void App::playReplayFrame(std::chrono::nanoseconds& now) {
    if (!m_player) {
        return;
    }
    // The recorded input takes the place of the real one; the window's own events (a close request) stay.
    m_replayEvents.clear();
    for (const platform::Event& event : m_events) {
        if (!platform::isReplayEvent(event)) {
            m_replayEvents.push_back(event);
        }
    }
    const platform::ReplayFrame* frame = m_player->next();
    m_replayedFrame = frame;
    if (frame == nullptr) {
        quit(); // a replay without frames
    } else {
        m_replayClock += frame->delta;
        m_replayEvents.insert(m_replayEvents.end(), frame->events.begin(), frame->events.end());
    }
    m_events.clear();
    for (const platform::Event& event : m_replayEvents) {
        m_events.push(event);
    }
    now = m_replayClock;
}

void App::saveReplay() {
    if (!m_recorder) {
        return;
    }
    m_recorder->setStateNames(m_stateHasher.names());
    const std::vector<std::byte> bytes = platform::serializeReplay(m_recorder->replay());
    if (const Result<void> written = m_platform->fileSystem().writeFile(m_config.recordReplay, bytes);
        written) {
        TESERRA_LOG_INFO(LogCategory::App, "Wrote the replay '{}': {} frames, {} bytes",
                         m_config.recordReplay, m_recorder->frameCount(), bytes.size());
    } else {
        TESERRA_LOG_ERROR(LogCategory::App, "Cannot write the replay '{}': {}", m_config.recordReplay,
                          written.error());
    }
}

void App::startServices() {
    const ServicesSettings& settings = m_config.services;
    if (!settings.discordApplicationId.empty()) {
        m_services.add(platform::makeDiscordServices({.applicationId = settings.discordApplicationId},
                                                     m_platform->clock()));
    }
    if (!settings.steam) {
        return;
    }
    // The library a game ships next to its executable; without it the game simply runs without Steam.
    platform::FileSystem& files = m_platform->fileSystem();
    const Result<std::string> directory = files.executableDirectory();
    const std::string library =
        directory ? *directory + "/" + std::string(platform::steamLibraryFileName()) : std::string{};
    if (library.empty() || !files.exists(library)) {
        if (settings.steamAppId != 0) {
            TESERRA_LOG_INFO(LogCategory::App, "Running without Steam: no {} next to the executable",
                             platform::steamLibraryFileName());
        }
        return;
    }
    Result<std::unique_ptr<platform::Services>> steam =
        platform::openSteamServices({.libraryPath = library, .appId = settings.steamAppId});
    if (!steam) {
        TESERRA_LOG_WARN(LogCategory::App, "Running without Steam: {}", steam.error());
        return;
    }
    m_services.add(std::move(*steam));
}

void App::loadAchievements() {
    const std::string& path = m_config.services.achievementsFile;
    if (path.empty() || !m_mounts.has_value()) {
        return;
    }
    const Result<std::vector<std::byte>> bytes = m_mounts->readFile(path);
    if (!bytes) {
        TESERRA_LOG_WARN(LogCategory::App, "The achievements file '{}' cannot be read: {}", path,
                         bytes.error());
        return;
    }
    const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    Result<assets::AchievementsFile> file = assets::AchievementsFile::parse(text);
    if (!file) {
        TESERRA_LOG_WARN(LogCategory::App, "The achievements file '{}' was not used: {}", path, file.error());
        return;
    }
    m_achievements = std::move(*file);
}

void App::loadPresence() {
    const std::string& path = m_config.services.presenceFile;
    if (path.empty() || !m_mounts.has_value()) {
        return;
    }
    const Result<std::vector<std::byte>> bytes = m_mounts->readFile(path);
    if (!bytes) {
        TESERRA_LOG_WARN(LogCategory::App, "The presence file '{}' cannot be read: {}", path, bytes.error());
        return;
    }
    const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    Result<assets::PresenceFile> file = assets::PresenceFile::parse(text);
    if (!file) {
        TESERRA_LOG_WARN(LogCategory::App, "The presence file '{}' was not used: {}", path, file.error());
        return;
    }
    m_presenceFile = std::move(*file);
    m_presenceStart =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
}

void App::updatePresence() {
    if (!m_presenceFile || m_presenceSent == m_presenceValues.revision()) {
        return;
    }
    m_services.setPresence(m_presenceFile->fill(m_presenceValues, m_presenceStart));
    m_presenceSent = m_presenceValues.revision();
}

void App::updateServices() {
    m_services.update();
    m_serviceEvents.clear();
    m_services.pollEvents(m_serviceEvents);
    for (const platform::ServiceEvent& event : m_serviceEvents) {
        if (const auto* status = std::get_if<platform::ServiceStatusChanged>(&event)) {
            TESERRA_LOG_INFO(LogCategory::App, "{} is {}", status->service,
                             status->status == platform::ServiceStatus::Connected ? "connected" : "offline");
        }
    }
    // A replay repeats the overlay of its run; the one over the replay itself does not count.
    const bool active = m_player ? m_replayedFrame != nullptr && m_replayedFrame->overlayActive
                                 : m_services.isOverlayActive();
    m_overlayOpened = active && !m_overlayActive;
    m_overlayActive = active;
    m_overlayPaused = m_config.services.pauseOnOverlay && active;
}

void App::hashFrameState(scene::Scene* active) {
    if (active == nullptr || (!m_recorder && !m_player)) {
        return;
    }
    if (m_player && !m_compareHashes) {
        // Once, at the first frame: the game has registered its own state by now.
        m_compareHashes = m_player->header().stateNames == m_stateHasher.names();
        if (!*m_compareHashes && !m_player->header().stateNames.empty()) {
            TESERRA_LOG_WARN(
                LogCategory::App,
                "The replay hashes other state than this game does: its frames are not compared");
        }
    }
    m_frameHashes.clear();
    m_stateHasher.hash(active->world(), m_frameHashes);
    if (m_recorder) {
        m_recorder->setStateHashes(m_frameHashes);
    }
    if (m_player && *m_compareHashes && m_replayedFrame != nullptr && !m_replayDrift) {
        if (const std::optional<usize> differs =
                scene::firstDifference(m_replayedFrame->stateHashes, m_frameHashes)) {
            m_replayDrift = ReplayDrift{.frame = m_player->position() - 1,
                                        .state = m_player->header().stateNames[*differs]};
            TESERRA_LOG_ERROR(LogCategory::App,
                              "The replay drifts from its recording at frame {}: {} differs",
                              m_replayDrift->frame, m_replayDrift->state);
        }
    }
}

void App::setVsync(bool enabled) {
    m_vsync = enabled;
    m_consoleVsync = enabled;
    if (m_device) {
        if (rhi::Swapchain* swapchain = m_device->swapchain()) {
            swapchain->setPresentMode(enabled ? rhi::PresentMode::Fifo : rhi::PresentMode::Immediate);
        }
    }
    TESERRA_LOG_INFO(LogCategory::App, "Vsync {}", enabled ? "on" : "off");
}

DisplaySettings App::displaySettings() const {
    DisplaySettings settings;
    settings.mode = m_window->mode();
    if (settings.mode != platform::WindowMode::Windowed) {
        settings.monitor = m_window->monitorIndex();
    }
    if (settings.mode == platform::WindowMode::ExclusiveFullscreen) {
        settings.videoMode = m_videoMode;
    }
    settings.vsync = vsync();
    settings.windowSize =
        settings.mode == platform::WindowMode::Windowed ? m_window->windowSize() : m_windowedSize;
    return settings;
}

void App::applyDisplaySettings(const DisplaySettings& settings) {
    setVsync(settings.vsync);
    platform::WindowModeOptions options{.monitor = settings.monitor, .videoMode = settings.videoMode};
    if (options.monitor && *options.monitor >= m_platform->monitors().size()) {
        TESERRA_LOG_WARN(LogCategory::App, "Monitor {} does not exist: the window's own is used",
                         *options.monitor);
        options.monitor.reset();
    }
    m_window->setMode(settings.mode, options);
    if (settings.mode == platform::WindowMode::Windowed && settings.windowSize.x > 0 &&
        settings.windowSize.y > 0) {
        m_window->setSize(settings.windowSize);
        m_windowedSize = settings.windowSize;
    }
    m_videoMode = settings.mode == platform::WindowMode::ExclusiveFullscreen ? settings.videoMode
                                                                             : platform::VideoMode{};
    TESERRA_LOG_INFO(LogCategory::App, "Display: {}, vsync {}", platform::windowModeName(settings.mode),
                     settings.vsync ? "on" : "off");
}

Result<void> App::saveDisplaySettings() const {
    if (m_config.displaySettingsFile.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::App, "AppConfig::displaySettingsFile is not set");
    }
    if (!m_mounts) {
        return fail(ErrorCode::NotFound, Module::App, "The App has no mounts to save '{}' to",
                    m_config.displaySettingsFile);
    }
    return engine::saveDisplaySettings(displaySettings(),
                                       assets::SaveData{*m_mounts, m_config.displaySettingsFile});
}

void App::loadDisplaySettingsFile() {
    if (m_config.displaySettingsFile.empty() || !m_mounts) {
        return;
    }
    const DisplaySettings base{.mode = m_config.windowMode,
                               .monitor = m_config.windowModeOptions.monitor,
                               .videoMode = m_config.windowModeOptions.videoMode,
                               .vsync = m_config.vsync,
                               .windowSize = m_config.windowSize};
    const std::optional<DisplaySettingsRead> loaded =
        loadDisplaySettings(assets::SaveData{*m_mounts, m_config.displaySettingsFile}, base);
    if (!loaded) {
        return;
    }
    const DisplaySettings& settings = loaded->settings;
    // The command line wins over the file for the window mode: `--fullscreen` is for this run only.
    bool fullscreenFlag = false;
    for (int i = 1; i < m_config.args.argc; ++i) {
        fullscreenFlag = fullscreenFlag || std::string_view(m_config.args.argv[i]) == "--fullscreen";
    }
    if (!fullscreenFlag) {
        m_config.windowMode = settings.mode;
        m_config.windowModeOptions.monitor = settings.monitor;
        m_config.windowModeOptions.videoMode = settings.videoMode;
    }
    if (m_config.windowModeOptions.monitor &&
        *m_config.windowModeOptions.monitor >= m_platform->monitors().size()) {
        TESERRA_LOG_WARN(LogCategory::App,
                         "Monitor {} of the display settings does not exist: the window's own is used",
                         *m_config.windowModeOptions.monitor);
        m_config.windowModeOptions.monitor.reset();
    }
    m_config.windowSize = settings.windowSize;
    m_config.vsync = settings.vsync;
    m_vsync = m_consoleVsync = settings.vsync; // registerConsole() took them from the config before the file
    TESERRA_LOG_INFO(LogCategory::App, "Display settings from '{}': {}, vsync {}",
                     m_config.displaySettingsFile, platform::windowModeName(m_config.windowMode),
                     m_config.vsync ? "on" : "off");
}

void App::setStretchMode(renderer::StretchMode mode) {
    m_config.sceneTarget.stretch = mode;
    m_consoleStretch = stretchModeName(mode);
    if (m_renderer != nullptr) {
        renderer::SceneTargetConfig config = m_renderer->sceneTarget();
        config.stretch = mode;
        m_renderer->setSceneTarget(config);
    }
    TESERRA_LOG_INFO(LogCategory::App, "Stretch mode {}", stretchModeName(mode));
}

renderer::StretchMode App::stretchMode() const noexcept {
    return m_renderer != nullptr ? m_renderer->sceneTarget().stretch : m_config.sceneTarget.stretch;
}

bool App::vsync() const noexcept {
    if (m_device) {
        if (const rhi::Swapchain* swapchain = m_device->swapchain()) {
            return swapchain->presentMode() == rhi::PresentMode::Fifo;
        }
    }
    return m_vsync;
}

void App::registerConsole() {
    m_console.setCheatsEnabled(m_config.cheats);
    m_console.addCommand("quit", "ends the run", [this] { quit(); });
    m_console.addCommand("seed", "prints the seed of this run", [this] { return std::format("{}", m_seed); });
    m_console.addCommand("exec", "runs the lines of a script file, such as assets://autoexec.cfg",
                         [this](const std::string& path) { return execConsoleFile(path); });
    m_vsync = m_consoleVsync = m_config.vsync;
    m_console.addVariable("render.vsync", "waits for the display's vertical blank when presenting",
                          m_consoleVsync);
    m_consoleStretch = stretchModeName(m_config.sceneTarget.stretch);
    m_console.addVariable("render.stretch",
                          "how a fixed-resolution scene fits the window: integer, fit, fill or stretch",
                          m_consoleStretch);
    m_console.addVariable("access.shake", "the share of the camera shake that moves the view, 0 to 1",
                          m_accessibility.shake, 0.0F, 1.0F, {.saved = true});
    m_console.addVariable("access.flash", "the share of sprite flashes that is drawn, 0 to 1",
                          m_accessibility.flash, 0.0F, 1.0F, {.saved = true});
    m_console.addVariable("access.lens", "whether chromatic aberration and distortion run",
                          m_accessibility.lensEffects, {.saved = true});
    m_console.addVariable("access.particles", "the share of the particles that are emitted, 0 to 1",
                          m_accessibility.particles, 0.0F, 1.0F, {.saved = true});
    m_console.addVariable("access.uiscale", "the size of the UI and its text, 0.5 to 3",
                          m_accessibility.uiScale, 0.5F, 3.0F, {.saved = true});
    m_console.addVariable(
        "access.colorblind", "the color vision correction: 0 off, 1 protanopia, 2 deuteranopia, 3 tritanopia",
        m_accessibility.colorblind, scene::kColorblindOff, scene::kColorblindTritanopia, {.saved = true});
    m_console.addVariable("access.colorblindstrength", "how much of the correction is applied, 0 to 1",
                          m_accessibility.colorblindStrength, 0.0F, 1.0F, {.saved = true});
    m_console.addVariable("access.contrast", "whether faint UI text is drawn black or white",
                          m_accessibility.highContrast, {.saved = true});
    m_console.addVariable("access.captions", "whether captions of sounds and speech are shown",
                          m_accessibility.captions, {.saved = true});
    m_console.addVariable("render.lighting", "whether the active scene is drawn with its lights and darkness",
                          m_consoleLighting);
    m_console.addVariable("render.post",
                          "whether the active scene's bloom, color grade, vignette, chromatic aberration and "
                          "distortion are drawn",
                          m_consolePost);
    // Up to a thread per hardware thread, or what the game asked for: more only takes turns on the cores.
    const u32 maxWorkers =
        std::max({std::thread::hardware_concurrency(), m_config.workerThreads.value_or(0U), 1U});
    m_console.addVariable("jobs.threads", "the job system's worker threads, applied between frames",
                          m_consoleWorkers.value, 0, static_cast<i32>(maxWorkers));
#if TESERRA_WITH_PROFILER
    m_consoleProfiler.value = m_consoleProfiler.applied = Profiler::instance().isRecording();
    m_console.addVariable("debug.profiler", "whether the engine profiler records frames",
                          m_consoleProfiler.value);
#endif
    m_console.addVariable("game.language", "the language of the game's text, such as en or fr",
                          m_consoleLanguage, {.saved = true});
    m_console.addVariable("time.scale", "the speed of game time in the active scene, 0 to 4",
                          m_consoleTimeScale, 0.0F, 4.0F);
}

void App::watchSceneFile(scene::Scene& scene, std::string path, scene::SceneLoad load) {
    TESERRA_ASSERT(m_scenes.owns(scene), "App::watchSceneFile() needs a scene created with App::scenes()");
    if (!m_assets.has_value()) {
        return;
    }
    assets::Asset<scene::SceneFile> asset = m_assets->load<scene::SceneFile>(path);
    const u32 version = asset.isLoaded() ? asset.version() : 0;
    m_watchedSceneFiles.push_back({.scene = &scene,
                                   .path = std::move(path),
                                   .asset = std::move(asset),
                                   .version = version,
                                   .load = std::move(load)});
}

void App::refreshReloadedScenes() {
    if (!m_assets.has_value()) {
        return;
    }
    const scene::SceneReadOptions options{.assets = &m_assets.value()};
    std::erase_if(m_watchedSceneFiles, [&](const WatchedSceneFile& watched) {
        return !m_scenes.owns(*watched.scene); // the scene was destroyed
    });
    for (WatchedSceneFile& watched : m_watchedSceneFiles) {
        if (!watched.asset.isLoaded() || watched.asset.version() == watched.version) {
            continue;
        }
        watched.version = watched.asset.version();
        Result<scene::SceneLoad> again = scene::reloadScene(watched.scene->world(), m_sceneSchema,
                                                            watched.asset.get().json, watched.load, options);
        if (again) {
            watched.load = std::move(*again);
            TESERRA_LOG_INFO(LogCategory::App, "Scene file '{}' read again: {} entities", watched.path,
                             watched.load.entities.size());
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "Scene file '{}' was not read again: {}", watched.path,
                             again.error());
        }
    }
    m_scenes.forEach([&](scene::Scene& scene) {
        const u32 rebuilt = scene::refreshPrefabInstances(scene.world(), m_sceneSchema, options);
        if (rebuilt > 0) {
            TESERRA_LOG_INFO(LogCategory::App, "Scene '{}': {} prefab instances made again", scene.name(),
                             rebuilt);
        }
    });
}

ConsoleResult App::execConsoleFile(std::string_view path) {
    constexpr u32 kMaxExecDepth = 8; // a script that runs itself ends here
    if (!m_mounts) {
        return {.ok = false, .output = "there are no mounts to read files from"};
    }
    if (m_execDepth >= kMaxExecDepth) {
        return {.ok = false, .output = std::format("exec of '{}' is nested too deep", path)};
    }
    const Result<std::vector<std::byte>> bytes = m_mounts->readFile(path);
    if (!bytes) {
        return {.ok = false, .output = std::format("cannot read '{}': {}", path, bytes.error())};
    }
    const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    ++m_execDepth;
    ConsoleResult result = m_console.executeScript(text);
    --m_execDepth;
    return result;
}

void App::runConsoleFiles() {
    for (const std::string& file : {m_config.autoexecFile, m_config.consoleConfigFile}) {
        if (file.empty() || !m_mounts || !m_mounts->stamp(file).has_value()) {
            continue; // no file yet is the first run, not a problem
        }
        const ConsoleResult result = execConsoleFile(file);
        if (result.ok) {
            TESERRA_LOG_INFO(LogCategory::App, "Ran {}", file);
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "{}: {}", file, result.output);
        }
    }
}

void App::saveConsoleConfig() const {
    if (m_config.consoleConfigFile.empty() || !m_mounts) {
        return;
    }
    const std::string script = m_console.savedVariablesScript();
    if (script.empty()) {
        return; // nothing is flagged saved: leave the file alone
    }
    const std::span<const std::byte> bytes = std::as_bytes(std::span(script));
    if (const Result<void> saved = m_mounts->writeFile(m_config.consoleConfigFile, bytes); !saved) {
        TESERRA_LOG_WARN(LogCategory::App, "The console variables were not saved: {}", saved.error());
    }
}

void App::loadLanguages() {
    if (m_mounts.has_value()) {
        for (const std::string& file : m_config.languageFiles) {
            const Result<std::vector<std::byte>> bytes = m_mounts->readFile(file);
            if (!bytes) {
                TESERRA_LOG_WARN(LogCategory::App, "The language file '{}' cannot be read: {}", file,
                                 bytes.error());
                continue;
            }
            if (const Result<platform::FileStamp> stamp = m_mounts->stamp(file)) {
                m_languageFiles.push_back({.path = file, .stamp = *stamp});
            }
            const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
            if (const Result<void> added = m_localizer.addLanguage(text); !added) {
                TESERRA_LOG_WARN(LogCategory::App, "The language file '{}' was not used: {}", file,
                                 added.error());
            }
        }
    }
    m_localizer.setFallback(m_config.fallbackLanguage);
    m_localizer.setLanguage(m_config.language.empty() ? m_config.fallbackLanguage : m_config.language);
    m_consoleLanguage = m_appliedLanguage = m_localizer.language();
}

void App::reloadLanguages() {
    if (!m_mounts.has_value()) {
        return;
    }
    for (LanguageFile& file : m_languageFiles) {
        const Result<platform::FileStamp> stamp = m_mounts->stamp(file.path);
        if (!stamp || *stamp == file.stamp) {
            continue;
        }
        file.stamp = *stamp; // a file that fails is not read again until it changes again
        const Result<std::vector<std::byte>> bytes = m_mounts->readFile(file.path);
        if (!bytes) {
            TESERRA_LOG_WARN(LogCategory::App, "The language file '{}' cannot be read again: {}", file.path,
                             bytes.error());
            continue;
        }
        const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        if (const Result<void> added = m_localizer.addLanguage(text); !added) {
            TESERRA_LOG_WARN(LogCategory::App, "The language file '{}' was not used, the old one stays: {}",
                             file.path, added.error());
        } else {
            TESERRA_LOG_INFO(LogCategory::App, "Reloaded the language file '{}'", file.path);
        }
    }
}

void App::runConsoleFlags() {
    const CommandLine& args = m_config.args;
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) !=
            "--set") { // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            continue;
        }
        const std::string_view setting =
            args.argv[++i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const usize equals = setting.find('=');
        if (equals == std::string_view::npos || equals == 0) {
            TESERRA_LOG_WARN(LogCategory::App, "--set needs name=value, got '{}'", setting);
            continue;
        }
        // The value is one word, whatever it holds.
        std::string value;
        for (const char c : setting.substr(equals + 1)) {
            if (c == '"' || c == '\\') {
                value += '\\';
            }
            value += c;
        }
        const ConsoleResult result =
            m_console.execute(std::format("{} \"{}\"", setting.substr(0, equals), value));
        if (result.ok) {
            TESERRA_LOG_INFO(LogCategory::App, "--set: {}", result.output);
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "--set {}: {}", setting, result.output);
        }
    }
}

int App::run(const AppCallbacks& callbacks) {
    if (!isInitialized()) {
        return 1;
    }
    TESERRA_LOG_INFO(LogCategory::App, "Running '{}'", m_config.title);
    runConsoleFiles(); // after the game added its variables, before the first frame
    runConsoleFlags(); // the command line wins over the files

    TESERRA_PROFILE_THREAD_NAME("Main");
    // While the window system resizes the window inside a poll (a border dragged on Windows), frames are
    // drawn from there, so the window shows the game at every size it passes through (#184).
    m_platform->setLiveResizeHandler([this, &callbacks] { liveResizeFrame(callbacks); });
    // The first frame's delta starts here; a replay has its own clock, which starts at 0.
    m_replayClock = std::chrono::nanoseconds{0};
    m_lastTick = m_player ? m_replayClock : m_platform->clock().now();
    m_frameTimer.tick(m_lastTick);
    m_lastReloadCheck = m_platform->clock().now();
    while (!m_quitting) {
        runFrame(callbacks);
    }
    m_platform->setLiveResizeHandler({});
    saveReplay();
    saveConsoleConfig();
    if (!m_config.displaySettingsFile.empty() && m_config.saveDisplaySettingsOnExit) {
        if (const Result<void> saved = saveDisplaySettings(); !saved) {
            TESERRA_LOG_WARN(LogCategory::App, "The display settings were not saved: {}", saved.error());
        }
    }

    TESERRA_LOG_INFO(LogCategory::App, "'{}' ended after {} frames with exit code {}", m_config.title,
                     m_frameCount, m_exitCode);
    return m_exitCode;
}

int App::run(scene::Scene& scene, const AppCallbacks& callbacks) {
    TESERRA_ASSERT(m_scenes.owns(scene), "App::run() needs a scene created with App::scenes()");
    m_scenes.switchTo(scene);
    m_scenes.beginFrame(); // active before the first frame
    return run(callbacks);
}

void App::runFrame(const AppCallbacks& callbacks) {
    beginFrame();
    {
        TESERRA_PROFILE_SCOPE("Poll events");
        if (m_paused) {
            m_platform->waitEvents(m_events, m_config.minimizedEventWait); // nothing to draw: do not spin
        } else {
            m_platform->pollEvents(m_events);
        }
    }
    // A live resize during the poll may have finished frames of its own; this finishes the last one it
    // began, with the events that came after.
    finishFrame(callbacks);
}

#if TESERRA_WITH_PROFILER
void App::collectGpuTimings() {
    if (!m_device) {
        return;
    }
    // Timings arrive a few frames late; each goes to the profiler frame its device frame was recorded in,
    // if that frame is still in the history.
    Profiler& profiler = Profiler::instance();
    m_device->forEachGpuTiming([&](const rhi::GpuTiming& timing) {
        ProfileFrame* const frame = profiler.frameByIndex(
            m_profilerFrameOfDeviceFrame[timing.frame % m_profilerFrameOfDeviceFrame.size()]);
        if (frame == nullptr || frame->gpuZones.size() == Profiler::kMaxGpuZones) {
            return;
        }
        frame->gpuZones.push_back(ProfileZone{.startNs = timing.startNs,
                                              .endNs = timing.endNs,
                                              .name = profiler.intern(timing.name),
                                              .depth = timing.depth,
                                              .thread = Profiler::kGpuThread});
    });
}
#endif

bool App::transitionTo(scene::Scene& scene, const SceneTransition& transition) {
    TESERRA_ASSERT(m_scenes.owns(scene), "transitionTo() needs a scene of scenes()");
    if (m_transition.target != nullptr) {
        return false;
    }
    TESERRA_ASSERT(transition.loadingScreen == nullptr ||
                       (transition.loadingScreen != &scene && m_scenes.owns(*transition.loadingScreen)),
                   "The loading screen of transitionTo() is another scene of scenes()");
    m_transition = {.target = &scene,
                    .stage = transition.loadingScreen != nullptr ? TransitionStage::ToLoading
                                                                 : TransitionStage::ToTarget,
                    .elapsed = 0.0F,
                    .options = transition,
                    .switched = false};
    // Now, so that a picture that is loaded meanwhile does not change the shape halfway.
    if (transition.shape == scene::FadeShape::Picture && !transition.picture.isLoaded()) {
        m_transition.options.shape = scene::FadeShape::Fade;
    }
    // The flash-rate limit of ADR-0037; a shorter fade or a NaN gets the minimum.
    if (!(transition.seconds >= kMinTransitionSeconds)) {
        m_transition.options.seconds = kMinTransitionSeconds;
        if (!m_loggedShortTransition) {
            m_loggedShortTransition = true;
            TESERRA_LOG_DEBUG(
                LogCategory::App,
                "A scene transition of {} s lasts {:.3f} s, the shortest one that keeps full-screen "
                "flashes under three a second (ADR-0037)",
                transition.seconds, kMinTransitionSeconds);
        }
    }
    return true;
}

void App::updateTransition(f32 seconds) {
    if (m_transition.target == nullptr) {
        return;
    }
    if (!m_scenes.owns(*m_transition.target)) {
        m_transition = {}; // the scene was destroyed: no change, and no fade left behind
        return;
    }
    m_transition.elapsed += seconds;
    const bool loaded = !m_assets.has_value() || m_assets->loadProgress().isDone();
    if (m_transition.stage == TransitionStage::Loading) {
        if (loaded && m_transition.elapsed >= m_transition.options.minLoadingSeconds) {
            m_transition.stage = TransitionStage::ToTarget;
            m_transition.elapsed = 0.0F;
            m_transition.switched = false;
        }
        return;
    }
    // The middle, when the picture is covered: the switch takes effect at the next frame boundary.
    if (!m_transition.switched && m_transition.elapsed >= m_transition.options.seconds * 0.5F) {
        if (m_transition.stage == TransitionStage::ToLoading &&
            (loaded || !m_scenes.owns(*m_transition.options.loadingScreen))) {
            m_transition.stage = TransitionStage::ToTarget; // nothing to wait for, or to show
        }
        m_scenes.switchTo(m_transition.stage == TransitionStage::ToLoading
                              ? *m_transition.options.loadingScreen
                              : *m_transition.target);
        m_transition.switched = true;
    }
    if (m_transition.elapsed < m_transition.options.seconds) {
        return;
    }
    if (m_transition.stage == TransitionStage::ToLoading) {
        m_transition.stage = TransitionStage::Loading;
        m_transition.elapsed = 0.0F;
    } else {
        m_transition = {};
    }
}

void App::beginFrame() {
    TESERRA_PROFILE_FRAME_MARK();
#if TESERRA_WITH_PROFILER
    Profiler::instance().endFrame(); // the engine profiler's frame boundary, read by the Profiler window
    collectGpuTimings();
#endif
    // The frame boundary: a scene switch requested during the previous frame takes effect here. The
    // active scene stays the same for the rest of the frame, whatever is requested during it.
    m_scenes.beginFrame();
    if (scene::Scene* const active = m_scenes.active()) {
        if (!active->started()) {
            active->world().resource<Random>().reseed(m_seed);
        }
        active->run(ecs::Phase::Startup); // only the first frame this scene runs
    }
    // A scene a tool plays starts the first frame it runs, not while the tool only edits it.
    if (scene::Scene* const view = m_gameView.scene; view != nullptr && view != m_scenes.active() &&
                                                     m_gameView.running && m_gameView.size.x != 0 &&
                                                     m_gameView.size.y != 0) {
        if (!view->started()) {
            view->world().resource<Random>().reseed(m_seed);
        }
        view->run(ecs::Phase::Startup);
    }
    m_input.beginFrame();
    m_windowInput.beginFrame();
    m_events.clear();
    m_frameOpen = true;
}

void App::liveResizeFrame(const AppCallbacks& callbacks) {
    if (!m_frameOpen) {
        return; // a frame finished from here quit
    }
    // The frame whose poll is underway, with the events so far, ending with the resize; then the next
    // one, whose events the poll goes on collecting.
    finishFrame(callbacks);
    if (!m_quitting) {
        beginFrame();
    }
}

// Without a sound device the mix advances only when it is read: read the frame's worth of samples and
// drop them, so voices reach their end and free up on time, as they would on a device (#403). A long
// stall reads at most kMaxOfflineMixSeconds, like a device that skips ahead.
void App::advanceOfflineMix() {
    if (m_audio->output() != audio::Output::Offline) {
        return;
    }
    const f32 seconds = std::min(m_frameTimer.deltaSeconds(), kMaxOfflineMixSeconds);
    const auto frames = static_cast<usize>(seconds * static_cast<f32>(m_audio->sampleRate()));
    m_offlineMix.resize(frames * m_audio->channels()); // within the capacity reserved at initialization
    if (!m_offlineMix.empty()) {
        m_audio->render(m_offlineMix);
    }
}

void App::finishFrame(const AppCallbacks& callbacks) {
    if (!m_frameOpen) {
        return;
    }
    m_frameOpen = false;
    updateAndRender(callbacks);
    advanceOfflineMix();
    m_audio->update();
    // After the frame's work was submitted: the device keeps GPU objects past the frames in flight.
    {
        TESERRA_PROFILE_SCOPE("Assets end frame");
        m_assets->endFrame();
    }
    ++m_frameCount;
    if (m_config.maxFrames != 0 && m_frameCount >= m_config.maxFrames && !m_quitting) {
        quit();
    }
    if (m_player && m_player->finished() && !m_quitting) {
        TESERRA_LOG_INFO(LogCategory::App, "The replay ended after {} frames", m_player->frameCount());
        quit(); // the last recorded frame has run
    }
}

void App::prepareScene(scene::Scene& scene, const SceneFrame& frame) {
    ecs::World& world = scene.world();
    if (platform::Input* input = world.tryResource<platform::Input>()) {
        *input = *frame.input; // keeps the capacity of its text
    } else {
        world.insertResource<platform::Input>(*frame.input);
    }
    if (scene::AccessibilitySettings* settings = world.tryResource<scene::AccessibilitySettings>()) {
        *settings = m_accessibility;
    }
    if (scene::UiSettings* ui = world.tryResource<scene::UiSettings>()) {
        ui->userScale = m_accessibility.uiScale;
        ui->deviceScale = m_services.deviceKind() == platform::DeviceKind::SteamDeck
                              ? m_config.services.handheldUiScale
                              : 1.0F;
    }
    if (scene::UiThemeSettings* theme = world.tryResource<scene::UiThemeSettings>();
        theme != nullptr && !theme->keep) {
        theme->theme = m_uiTheme;
    }
    if (scene::SceneFade* fade = world.tryResource<scene::SceneFade>()) {
        // The App owns it: the fade of a transition, or none (a scene that was left covered starts
        // clear, and a scene a tool shows has none).
        *fade = frame.active && m_transition.target != nullptr && !isShowingLoadingScreen()
                    ? scene::SceneFade{.color = m_transition.options.color,
                                       // The frame that asks for the switch still draws the old scene:
                                       // it is all covered, however long the frame was.
                                       .amount = m_scenes.hasPendingSwitch()
                                                     ? 1.0F
                                                     : scene::fadeAmount(m_transition.elapsed,
                                                                         m_transition.options.seconds),
                                       .shape = m_transition.options.shape,
                                       .uncover = m_transition.switched,
                                       .direction = m_transition.options.direction,
                                       .center = m_transition.options.center,
                                       .softness = m_transition.options.softness}
                    : scene::SceneFade{};
        if (fade->shape == scene::FadeShape::Picture) {
            const renderer::Texture& picture = m_transition.options.picture.get();
            fade->picture = picture.handle();
            fade->pictureSrgb = rhi::formatInfo(picture.format()).isSrgb;
        }
    }
    if (scene::AnimationContext* animation = world.tryResource<scene::AnimationContext>()) {
        animation->schema = &m_sceneSchema; // the clips read fields through the App's schema
    }
    if (scene::LocalizationContext* localization = world.tryResource<scene::LocalizationContext>()) {
        localization->localizer = &m_localizer;
    }
    if (platform::GameServices* services = world.tryResource<platform::GameServices>()) {
        services->services = &m_services;
        services->presence = &m_presenceValues;
    } else {
        world.insertResource<platform::GameServices>(
            platform::GameServices{.services = &m_services, .presence = &m_presenceValues});
    }
    if (platform::InputActions* actions = world.tryResource<platform::InputActions>()) {
        *actions = m_actions;
    } else {
        world.insertResource<platform::InputActions>(m_actions);
    }
    // What the UI lays out on and where the mouse is: the window, or the game view a tool shows.
    if (scene::UiScreen* screen = world.tryResource<scene::UiScreen>()) {
        const platform::Input& input = *frame.input;
        screen->outputSize = frame.outputSize;
        screen->windowSize = frame.windowSize;
        screen->mousePosition = input.mousePosition();
        screen->mouseDown = input.isDown(platform::MouseButton::Left);
        screen->mousePressed = input.wasPressed(platform::MouseButton::Left);
        screen->mouseReleased = input.wasReleased(platform::MouseButton::Left);
        screen->mouseSecondaryPressed = input.wasPressed(platform::MouseButton::Right);
        screen->scroll = input.scrollDelta();
        fillUiNavigation(*screen, input, *frame.ui);
        screen->edit.reset();
        const scene::UiFocus* focus = world.tryResource<scene::UiFocus>();
        ecs::Entity textField{};
        if (focus != nullptr && !focus->focused.isNull() && world.isAlive(focus->focused) &&
            world.has<scene::UiTextInput>(focus->focused)) {
            fillUiTextEdit(*screen, input, *frame.ui);
            textField = focus->focused;
        }
        if (frame.active && textField != m_keyboardField) {
            m_keyboardField = textField;
            if (!textField.isNull()) {
                showOnScreenKeyboard(world, textField, *screen);
            }
        }
    }
    if (world.tryResource<audio::Audio>() == nullptr) {
        world.insertResource<audio::Audio>(audio::Audio{.engine = m_audio.get()});
    }
    if (world.tryResource<scene::DefaultFont>() == nullptr) {
        world.insertResource<scene::DefaultFont>(scene::DefaultFont{.font = m_defaultFont});
    }
    // Waves of parallel() systems run on the App's workers (threading.md); the Jobs window can turn
    // it off.
    scene.systems().setJobSystem(m_jobs.get());
    scene.systems().setParallel(m_parallelSystems);
}

void App::updateAndRender(const AppCallbacks& callbacks) {
#if TESERRA_WITH_DEBUG_UI
    // The Jobs window's worker count, applied between frames: no job runs now.
    if (const std::optional<u32> workers = m_jobsWindow.takeRequestedWorkerCount()) {
        TESERRA_LOG_INFO(LogCategory::App, "Job system: {} worker threads (was {})", *workers,
                         m_jobs->workerCount());
        m_jobs->setWorkerCount(*workers);
    }
#endif
    // The console's `jobs.threads`, applied between frames too; a change in the Jobs window shows in it.
    if (const std::optional<i32> workers = m_consoleWorkers.sync(static_cast<i32>(m_jobs->workerCount()))) {
        TESERRA_LOG_INFO(LogCategory::App, "Job system: {} worker threads (was {})", *workers,
                         m_jobs->workerCount());
        m_jobs->setWorkerCount(static_cast<u32>(*workers));
    }
#if TESERRA_WITH_PROFILER
    // The console's `debug.profiler`; the Profiler window's Record box shows in it.
    if (const std::optional<bool> recording = m_consoleProfiler.sync(Profiler::instance().isRecording())) {
        Profiler::instance().setRecording(*recording);
    }
#endif
    scene::Scene* const active = m_scenes.active();
    const auto runPhase = [this, active, &callbacks](ecs::Phase phase) {
        if (active != nullptr) {
            active->run(phase);
        }
        // A scene a tool edits runs only what keeps its UI and transforms up to date (GameView::running).
        scene::Scene* const view = viewScene(callbacks, active);
        if (view != nullptr &&
            (m_gameView.running || (phase != ecs::Phase::FixedUpdate && phase != ecs::Phase::Update))) {
            view->run(phase);
        }
    };

    std::chrono::nanoseconds frameTime =
        m_config.frameTime ? m_lastTick + *m_config.frameTime : m_platform->clock().now();
    if (m_player) {
        playReplayFrame(frameTime);
    } else if (callbacks.bot) {
        m_botEvents.clear();
        callbacks.bot(*this, m_botEvents);
        for (const platform::Event& event : m_botEvents) {
            m_events.push(event);
        }
    }
    updateServices();
    // Before the game sees anything of the frame, so the frame of a crash is in the replay.
    if (m_crashReplay &&
        !m_crashReplay->writeFrame(frameTime - m_lastTick, m_events.events(), m_overlayActive)) {
        m_crashReplay.reset();
    }
    {
        TESERRA_PROFILE_SCOPE("Events");
        for (const platform::Event& event : m_events) {
#if TESERRA_WITH_DEBUG_UI
            if (debugUiTakes(event)) {
                continue;
            }
#endif
            m_windowInput.processEvent(event);
            processGameEvent(event);
            if (callbacks.onEvent) {
                callbacks.onEvent(*this, event);
            }
            if (std::holds_alternative<platform::WindowCloseRequested>(event) && !m_quitting &&
                (!callbacks.onCloseRequest || callbacks.onCloseRequest(*this))) {
                quit();
            }
            if (const auto* resized = std::get_if<platform::WindowResized>(&event)) {
                if (rhi::Swapchain* swapchain = m_device ? m_device->swapchain() : nullptr) {
                    swapchain->resize(resized->framebufferSize);
                }
            }
        }
    }
    if (m_overlayOpened) {
        // The overlay takes the keyboard and the mouse: keys held under it would stay down.
        m_input.processEvent(platform::FocusChanged{.focused = false});
    }
    m_actions.update(m_input,
                     std::clamp(std::chrono::duration<f32>(frameTime - m_lastTick).count(), 0.0F, 0.25F));

    m_frameTimer.tick(frameTime);
    if (m_recorder) {
        m_recorder->recordFrame(frameTime - m_lastTick, m_events.events(), m_overlayActive);
    }
    m_lastTick = frameTime;
    // Without an image, the frame stops here: the simulation pauses until the window is restored.
    m_paused = hasNoImage();
    if (m_paused) {
        return;
    }
    if (m_assets.has_value() && !m_assets->loadProgress().isDone()) {
        TESERRA_PROFILE_SCOPE("Assets finish loads");
        if (m_recorder || m_player) {
            m_assets->waitForLoads();
        } else {
            m_assets->finishLoads(m_config.assetLoadBudget);
        }
    }
    if (m_config.hotReload.enabled && (m_assets.has_value() || !m_languageFiles.empty())) {
        const std::chrono::nanoseconds now = m_platform->clock().now();
        if (now - m_lastReloadCheck >= m_config.hotReload.interval) {
            TESERRA_PROFILE_SCOPE("Assets hot reload");
            m_lastReloadCheck = now;
            if (m_assets.has_value() && m_assets->reloadChanged() > 0) {
                refreshReloadedScenes();
            }
            reloadLanguages();
        }
    }
#if TESERRA_WITH_DEBUG_UI
    m_frameTimes[m_frameTimeNext] = m_frameTimer.deltaSeconds() * 1000.0F;
    m_frameTimeNext = (m_frameTimeNext + 1) % kFrameTimeCount;
    m_frameTimesRecorded = std::min(m_frameTimesRecorded + 1, kFrameTimeCount);
    beginDebugUiFrame();
#endif
    if (m_consoleVsync != m_vsync) {
        setVsync(m_consoleVsync); // the console's `render.vsync` changed
    }
    if (m_window->mode() == platform::WindowMode::Windowed && !m_window->isMinimized()) {
        // What displaySettings() says about the window once it goes fullscreen.
        if (const UVec2 size = m_window->windowSize(); size.x > 0 && size.y > 0) {
            m_windowedSize = size;
        }
    }
    if (m_consoleStretch != stretchModeName(stretchMode())) {
        // The console's `render.stretch` changed: a name that is none of the modes is put back.
        if (const std::optional<renderer::StretchMode> mode =
                renderer::stretchModeFromName(m_consoleStretch)) {
            setStretchMode(*mode);
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "render.stretch: '{}' is not integer, fit, fill or stretch",
                             m_consoleStretch);
            m_consoleStretch = stretchModeName(stretchMode());
        }
    }
    // The language: the console's `game.language` wins when it changed, else a change through localizer() is
    // shown in the variable.
    if (m_consoleLanguage != m_appliedLanguage) {
        m_localizer.setLanguage(m_consoleLanguage);
    } else if (m_localizer.language() != m_appliedLanguage) {
        m_consoleLanguage = m_localizer.language();
    }
    m_appliedLanguage = m_localizer.language();
    updateTransition(m_frameTimer.deltaSeconds());
    // The scene a tool shows, when it is not the active one, takes the game's part: the game's input, the
    // texture's size and the console's time and lighting; the active scene is then the tool's window.
    scene::Scene* const view = viewScene(callbacks, active);
    scene::Scene* const game = view != nullptr ? view : active;
    if (game != nullptr) {
        if (m_consoleTimeScale != m_appliedTimeScale) {
            game->time().setTimeScale(m_consoleTimeScale); // the console's `time.scale` changed
            m_appliedTimeScale = m_consoleTimeScale;
        }
        if (m_consoleLighting != m_appliedLighting) {
            if (auto* ambient = game->world().tryResource<scene::AmbientLight>()) {
                ambient->enabled = m_consoleLighting; // the console's `render.lighting` changed
            }
            m_appliedLighting = m_consoleLighting;
        }
    }
    if (active != nullptr) {
        // Under a service's overlay game time stands still; the frame is still drawn under it.
        active->time().advance(m_overlayPaused ? 0.0F : m_frameTimer.deltaSeconds(),
                               m_fixedStep.stepSeconds());
        const UVec2 windowSize = m_window ? m_window->windowSize() : UVec2{0U};
        prepareScene(*active, view != nullptr ? SceneFrame{.input = &m_windowInput,
                                                           .outputSize = windowOutputSize(),
                                                           .windowSize = windowSize,
                                                           .ui = &m_toolUi}
                                              : SceneFrame{.input = &m_input,
                                                           .outputSize = gameOutputSize(callbacks),
                                                           .windowSize = drawsGameView(callbacks)
                                                                             ? UVec2(gameViewShownAt().size)
                                                                             : windowSize,
                                                           .ui = &m_gameUi});
    }
    std::chrono::nanoseconds viewDelta{0};
    if (view != nullptr) {
        if (m_gameView.running && !m_overlayPaused) {
            viewDelta = m_gameView.singleStep ? m_viewFixedStep.step() : m_frameTimer.delta();
        }
        view->time().advance(std::chrono::duration<f32>(viewDelta).count(), m_viewFixedStep.stepSeconds());
        prepareScene(*view, {.input = &m_input,
                             .outputSize = m_gameView.size,
                             .windowSize = UVec2(gameViewShownAt().size),
                             .ui = &m_gameUi,
                             .active = false});
    }
    runPhase(ecs::Phase::PreUpdate);
    if (active != nullptr && m_window) {
        // A copy or cut of a text field goes to the system clipboard.
        if (const scene::UiScreen* screen = active->world().tryResource<scene::UiScreen>();
            screen != nullptr && !screen->copied.empty()) {
            m_window->setClipboardText(screen->copied);
        }
    }

    // Fixed steps run on game time: slowed, stopped or frozen like the scene's.
    std::chrono::nanoseconds gameDelta = m_frameTimer.delta();
    if (active != nullptr && active->time().deltaSeconds() != active->time().unscaledDeltaSeconds()) {
        gameDelta = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<f32>(active->time().deltaSeconds()));
    }
    if (m_overlayPaused) {
        gameDelta = std::chrono::nanoseconds{0};
    }
    const u32 steps = m_fixedStep.advance(gameDelta);
    if (active != nullptr) {
        active->time().setFixedStepFraction(m_fixedStep.fraction());
    }
#if TESERRA_WITH_DEBUG_UI
    m_lastFixedSteps = steps;
#endif
    if (m_fixedStep.lastDroppedSteps() != 0) {
        TESERRA_LOG_WARN(LogCategory::App, "Frame took {} ms: skipped {} fixed steps to catch up",
                         std::chrono::duration_cast<std::chrono::milliseconds>(m_frameTimer.delta()).count(),
                         m_fixedStep.lastDroppedSteps());
    }
    for (u32 step = 0; step < steps; ++step) {
        if (active != nullptr) {
            active->run(ecs::Phase::FixedUpdate);
        }
        if (callbacks.fixedUpdate) {
            callbacks.fixedUpdate(*this, m_fixedStep.stepSeconds());
        }
    }
    // The scene a tool plays steps on its own time, slowed or stopped like it.
    if (view != nullptr && m_gameView.running) {
        if (view->time().deltaSeconds() != view->time().unscaledDeltaSeconds()) {
            viewDelta = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::duration<f32>(view->time().deltaSeconds()));
        }
        const u32 viewSteps = m_viewFixedStep.advance(viewDelta);
        view->time().setFixedStepFraction(m_viewFixedStep.fraction());
        for (u32 step = 0; step < viewSteps; ++step) {
            view->run(ecs::Phase::FixedUpdate);
        }
    }

    runPhase(ecs::Phase::Update);
    if (callbacks.update) {
        callbacks.update(*this, m_frameTimer.deltaSeconds());
    }
    runPhase(ecs::Phase::PostUpdate);
    // After the updates, so a stat a system set this frame unlocks its achievement this frame.
    if (m_achievements.hasRules()) {
        m_achievements.unlockReached(m_services);
    }
    updatePresence();
    hashFrameState(active);
    // The App's renderer draws the scenes unless the game renders itself.
    const renderer::Renderer* const drawer = m_device && !callbacks.render ? &renderer() : nullptr;
    if (drawer != nullptr && !m_chunkMeshes) {
        m_chunkMeshes = std::make_unique<renderer::ChunkMeshCache>(*m_device);
    }
    // GPU emitters run on the CPU in a scene the App does not render, or when GPU particles are off.
    if (drawer != nullptr && m_drawsGpuParticles && !m_gpuParticlePools) {
        m_gpuParticlePools = std::make_unique<renderer::GpuParticlePoolCache>(*m_device);
    }
    // What extraction needs to know of where a scene is drawn. The caches of chunk meshes and GPU particles
    // belong to the game's scene: a tool's window shares none.
    const auto prepareExtraction = [&](scene::Scene& drawn, UVec2 outputSize, bool isGame) {
        if (auto* extraction = drawn.world().tryResource<scene::RenderExtraction>()) {
            extraction->targetSize = drawer != nullptr ? drawer->sceneSize(outputSize) : outputSize;
            extraction->renderer = drawer;
            extraction->toolView = isGame ? m_gameView.camera : std::nullopt;
            extraction->postEffects = m_consolePost;
            extraction->chunkMeshes = isGame ? m_chunkMeshes.get() : nullptr;
            extraction->gpuParticles = isGame && drawer != nullptr ? m_gpuParticlePools.get() : nullptr;
        }
    };
    if (view != nullptr) {
        prepareExtraction(*view, m_gameView.size, true);
        if (active != nullptr) {
            prepareExtraction(*active, windowOutputSize(), false);
        }
    } else if (active != nullptr) {
        prepareExtraction(*active, gameOutputSize(callbacks), true);
    }
    runPhase(ecs::Phase::Extract);
#if TESERRA_WITH_DEBUG_UI
    endDebugUiFrame();
#endif

    render(callbacks, active);
    runPhase(ecs::Phase::Last);
}

void App::render(const AppCallbacks& callbacks, scene::Scene* active) {
    if (!m_device) {
        return;
    }
    TESERRA_PROFILE_SCOPE("Render");
    rhi::Device& device = *m_device;
    rhi::Swapchain* swapchain = device.swapchain();
#if TESERRA_WITH_PROFILER
    // GPU timings of this device frame belong to the profiler frame being recorded now (#371).
    device.setGpuTiming(Profiler::instance().isRecording());
    m_profilerFrameOfDeviceFrame[device.frameNumber() % m_profilerFrameOfDeviceFrame.size()] =
        Profiler::instance().currentFrameIndex();
#endif
    device.beginFrame();
    m_backbuffer = swapchain != nullptr ? swapchain->acquireNextImage() : rhi::TextureHandle{};
    // Without an image (minimized window), there is nothing to render into or present this frame.
    if (!m_backbuffer.isNull()) {
        rhi::CommandList& commands = device.acquireCommandList();
        // The scene of the game view, or the active one, is the one drawn in full.
        scene::Scene* const view = viewScene(callbacks, active);
        scene::Scene* const drawn = view != nullptr ? view : active;
        const scene::RenderExtraction* extraction =
            drawn != nullptr ? drawn->world().tryResource<scene::RenderExtraction>() : nullptr;
        renderer::Renderer* sceneDrawer = !callbacks.render && extraction != nullptr ? &renderer() : nullptr;
        const renderer::FrameTarget window{
            .texture = m_backbuffer, .format = swapchain->format(), .size = swapchain->size()};
        const renderer::FrameTarget* gameView = drawsGameView(callbacks) ? updateGameViewTarget() : nullptr;
        if (callbacks.render) {
            callbacks.render(*this, commands);
        } else if (sceneDrawer != nullptr) {
            sceneDrawer->render(extraction->packet, gameView != nullptr ? *gameView : window, commands);
        }
        if (gameView != nullptr || (!callbacks.render && sceneDrawer == nullptr)) {
            // Cleared: under a game view the window is the tool's, and a frame without a scene shows nothing.
            commands.beginRenderPass(
                {.colorAttachments = {{.texture = m_backbuffer, .loadOp = rhi::LoadOp::Clear}}});
            commands.endRenderPass();
        }
        // A tool's window over it all: the active scene's UI, with the game view's texture where it shows it.
        if (const scene::RenderExtraction* tool =
                view != nullptr && sceneDrawer != nullptr && active != nullptr
                    ? active->world().tryResource<scene::RenderExtraction>()
                    : nullptr) {
            sceneDrawer->renderUi(tool->packet, window, commands);
        }
#if TESERRA_WITH_DEBUG_UI
        renderDebugUi(window, commands);
#endif
        device.submit(commands);
        // With vsync, presenting is what paces the loop.
        TESERRA_PROFILE_SCOPE("Present");
        swapchain->present();
    }
    m_backbuffer = {};
    device.endFrame();
}

void App::setGameView(const GameView& view) {
    if (m_gameView.input && !view.input) {
        // What the game saw held is let go, as when the window loses the focus.
        m_input.processEvent(platform::FocusChanged{.focused = false});
    }
    const bool resized = view.size != m_gameView.size;
    if (resized && !m_gameViewTarget.isNull()) {
        renderer().destroyRenderTarget(m_gameViewTarget);
        m_gameViewTarget = {};
    }
    m_gameView = view;
    // The target of the new size is there at once, so a tool that shows it has it this frame, not an empty
    // view for as long as a splitter or the window is dragged.
    if (resized && m_device && view.size.x != 0 && view.size.y != 0) {
        static_cast<void>(updateGameViewTarget());
    }
}

bool App::drawsGameView(const AppCallbacks& callbacks) const noexcept {
    return m_device && !callbacks.render && m_gameView.size.x != 0 && m_gameView.size.y != 0;
}

scene::Scene* App::viewScene(const AppCallbacks& callbacks, const scene::Scene* active) const noexcept {
    return drawsGameView(callbacks) && m_gameView.scene != active ? m_gameView.scene : nullptr;
}

UVec2 App::gameOutputSize(const AppCallbacks& callbacks) const noexcept {
    return drawsGameView(callbacks) ? m_gameView.size : windowOutputSize();
}

UVec2 App::windowOutputSize() const noexcept {
    const rhi::Swapchain* swapchain = m_device ? m_device->swapchain() : nullptr;
    return swapchain != nullptr ? swapchain->size() : UVec2{0U};
}

Rect App::gameViewShownAt() const noexcept {
    if (m_gameView.size.x == 0 || m_gameView.size.y == 0) {
        return Rect{};
    }
    if (m_gameView.shownAt.size.x <= 0.0F || m_gameView.shownAt.size.y <= 0.0F) {
        return Rect{.position = m_gameView.shownAt.position, .size = Vec2(m_gameView.size)};
    }
    return m_gameView.shownAt;
}

void App::processGameEvent(const platform::Event& event) {
    if (!m_gameView.input) {
        // A tool has the input; the game still learns which gamepads there are and when the window's focus
        // goes.
        if (std::holds_alternative<platform::GamepadConnectionChanged>(event) ||
            std::holds_alternative<platform::FocusChanged>(event)) {
            m_input.processEvent(event);
        }
        return;
    }
    if (const auto* moved = std::get_if<platform::MouseMoved>(&event)) {
        // The game's mouse is measured from the corner of the part of the window it is shown in.
        m_input.processEvent(platform::MouseMoved{.position = moved->position - gameViewShownAt().position});
        return;
    }
    m_input.processEvent(event);
}

const renderer::FrameTarget* App::updateGameViewTarget() {
    renderer::Renderer& drawer = renderer();
    if (m_gameViewTarget.isNull()) {
        const rhi::Swapchain* swapchain = m_device->swapchain();
        Result<renderer::RenderTargetHandle> created = drawer.createRenderTarget(
            {.size = m_gameView.size,
             .colorFormat = swapchain != nullptr ? swapchain->format() : rhi::Format::Rgba8Srgb,
             .depthFormat = rhi::Format::Undefined,
             .debugName = "Game view"});
        if (!created) {
            TESERRA_LOG_ERROR(LogCategory::App, "Cannot create the game view: {}", created.error());
            m_gameView.size = UVec2{0U}; // drawn into the window from now on
            return nullptr;
        }
        m_gameViewTarget = *created;
    }
    return drawer.renderTarget(m_gameViewTarget);
}

bool App::hasNoImage() const noexcept {
    const rhi::Swapchain* swapchain = m_device ? m_device->swapchain() : nullptr;
    return swapchain != nullptr && (swapchain->size().x == 0 || swapchain->size().y == 0);
}

renderer::Renderer& App::renderer() {
    // The message is formatted only when the assertion fails, and then m_initError holds the error.
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    TESERRA_ASSERT(m_renderer != nullptr, "The App has no renderer: AppConfig::backend is std::nullopt");
    return *m_renderer;
}

void App::fillUiNavigation(scene::UiScreen& screen, const platform::Input& input, UiInputMemory& memory) {
    const std::optional<u32> pad = input.firstGamepad();
    const Vec2 stick = pad ? input.stick(*pad, platform::GamepadStick::Left) : Vec2{0.0F};
    // The stick counts once when it goes past half way, until it comes back.
    const auto held = [](f32 value) { return value > 0.5F; };
    const bool up = held(stick.y);
    const bool down = held(-stick.y);
    const bool left = held(-stick.x);
    const bool right = held(stick.x);
    const auto pressed = [&](platform::Key key, platform::GamepadButton button) {
        return input.wasPressed(key) || (pad && input.wasPressed(*pad, button));
    };
    screen.navUp = pressed(platform::Key::Up, platform::GamepadButton::DpadUp) || (up && !memory.stickWas.up);
    screen.navDown =
        pressed(platform::Key::Down, platform::GamepadButton::DpadDown) || (down && !memory.stickWas.down);
    screen.navLeft =
        pressed(platform::Key::Left, platform::GamepadButton::DpadLeft) || (left && !memory.stickWas.left);
    screen.navRight = pressed(platform::Key::Right, platform::GamepadButton::DpadRight) ||
                      (right && !memory.stickWas.right);
    screen.confirm = pressed(platform::Key::Enter, platform::GamepadButton::South);
    screen.cancel = pressed(platform::Key::Escape, platform::GamepadButton::East);
    screen.shift = input.isDown(platform::Key::LeftShift) || input.isDown(platform::Key::RightShift);
    screen.control = input.isDown(platform::Key::LeftControl) || input.isDown(platform::Key::RightControl);
    memory.stickWas = {.left = left, .up = up, .right = right, .down = down};
}

void App::showOnScreenKeyboard(ecs::World& world, ecs::Entity field, const scene::UiScreen& screen) {
    // A player on a controller, or on a Steam Deck, has no keyboard to type with.
    if (m_actions.lastDevice() != platform::InputDevice::Gamepad &&
        m_services.deviceKind() != platform::DeviceKind::SteamDeck) {
        return;
    }
    const scene::UiResolved* resolved = world.tryGet<scene::UiResolved>(field);
    const scene::UiSettings* settings = world.tryResource<scene::UiSettings>();
    if (resolved == nullptr || settings == nullptr) {
        return;
    }
    // The rect's top-left and bottom-right corners: UI units go up from the bottom, windows down from the
    // top.
    const Rect rect = resolved->rect;
    const Vec2 topLeft = scene::uiToWindow(*settings, screen, rect.position + Vec2{0.0F, rect.size.y});
    const Vec2 bottomRight = scene::uiToWindow(*settings, screen, rect.position + Vec2{rect.size.x, 0.0F});
    m_services.showTextInput({.x = static_cast<i32>(topLeft.x),
                              .y = static_cast<i32>(topLeft.y),
                              .width = static_cast<i32>(bottomRight.x - topLeft.x),
                              .height = static_cast<i32>(bottomRight.y - topLeft.y)});
}

void App::fillUiTextEdit(scene::UiScreen& screen, const platform::Input& input, UiInputMemory& memory) {
    scene::UiTextEdit& edit = screen.edit;
    edit.typed = input.text();
    const f32 dt = m_frameTimer.deltaSeconds();
    // A key counts when it goes down, and again every 0.03 s once it was held for 0.4 s.
    const auto repeating = [&](platform::Key key, usize slot) {
        if (input.wasPressed(key)) {
            memory.keyRepeat[slot] = 0.4F;
            return true;
        }
        if (!input.isDown(key)) {
            memory.keyRepeat[slot] = 0.0F;
            return false;
        }
        memory.keyRepeat[slot] -= dt;
        if (memory.keyRepeat[slot] > 0.0F) {
            return false;
        }
        memory.keyRepeat[slot] += 0.03F;
        return true;
    };
    edit.backspace = repeating(platform::Key::Backspace, 0);
    edit.del = repeating(platform::Key::Delete, 1);
    edit.left = repeating(platform::Key::Left, 2);
    edit.right = repeating(platform::Key::Right, 3);
    edit.home = repeating(platform::Key::Home, 4);
    edit.end = repeating(platform::Key::End, 5);
    edit.shift = input.isDown(platform::Key::LeftShift) || input.isDown(platform::Key::RightShift);
    const bool control =
        input.isDown(platform::Key::LeftControl) || input.isDown(platform::Key::RightControl);
    edit.selectAll = control && input.wasPressed(platform::Key::A);
    edit.copy = control && input.wasPressed(platform::Key::C);
    edit.cut = control && input.wasPressed(platform::Key::X);
    edit.paste = control && input.wasPressed(platform::Key::V);
    if (edit.paste && m_window) {
        edit.pasteText = m_window->clipboardText(); // read only when asked for
    }
}

Result<void> App::createRenderer() {
    TESERRA_TRY_ASSIGN(std::unique_ptr<renderer::Renderer> created,
                       renderer::Renderer::create(*m_device, {.scene = m_config.sceneTarget}));
    TESERRA_TRY_ASSIGN(
        std::unique_ptr<renderer::SpritePass> sprites,
        renderer::SpritePass::create(*m_device, created->frameGroupLayout(), m_config.spritePass));
    m_drawsGpuParticles = sprites->drawsGpuParticles();
#if TESERRA_WITH_DEBUG_UI
    m_spritePass = sprites.get();
#endif
    // The game UI draws with the sprite pass's pipelines, after the scene is composited.
    auto ui = std::make_unique<renderer::UiPass>(*sprites);
    // Lines under the scene (a tool's grid) before its sprites, which draw over them.
    TESERRA_TRY_ASSIGN(
        std::unique_ptr<renderer::DebugPass> underlay,
        renderer::DebugPass::create(*m_device, created->frameGroupLayout(), renderer::DebugLayer::Under));
    created->addPass(std::move(underlay));
    created->addPass(std::move(sprites));
    created->addOverlayPass(std::move(ui));
    TESERRA_TRY_ASSIGN(std::unique_ptr<renderer::DebugPass> debug,
                       renderer::DebugPass::create(*m_device, created->frameGroupLayout()));
#if TESERRA_WITH_DEBUG_UI
    m_debugPass = debug.get();
#endif
    created->addPass(std::move(debug));
    m_renderer = std::move(created);
    return {};
}

void App::quit(int exitCode) noexcept {
    m_quitting = true;
    m_exitCode = exitCode;
}

Result<void> App::mountAssets() {
    platform::FileSystem& fileSystem = m_platform->fileSystem();
    assets::MountTable& mounts = m_mounts.emplace(fileSystem);
    TESERRA_TRY_ASSIGN(const std::string executableDirectory, fileSystem.executableDirectory());

    for (const AssetMount& mount : m_config.mounts) {
        // An empty directory stays empty, so that mount() reports it.
        const std::string path = mount.directory.empty() || isAbsoluteDirectory(mount.directory)
                                     ? mount.directory
                                     : executableDirectory + '/' + mount.directory;
        TESERRA_TRY(mountListed(mounts, mount.scheme, path));
    }
    for (const std::string_view scheme : kDefaultMounts) {
        if (mounts.isMounted(scheme)) {
            continue;
        }
        // An export has a pack next to the executable; a development build has the directory, which may be
        // missing.
        const std::string base = executableDirectory + '/' + std::string(scheme);
        if (const std::string pack = base + ".tpak"; fileSystem.exists(pack)) {
            TESERRA_TRY(mounts.mountPack(scheme, pack));
            TESERRA_LOG_INFO(LogCategory::App, "Reading {}:// from the pack '{}'", scheme, pack);
            // A pack left next to a development build would hide every edit of the folder.
            if (fileSystem.exists(base)) {
                TESERRA_LOG_WARN(
                    LogCategory::App,
                    "Both '{}' and '{}' exist: {}:// reads the pack, so the folder's files are not "
                    "read; delete the pack to read the folder",
                    pack, base, scheme);
            }
        } else {
            TESERRA_TRY(mounts.mount(scheme, base));
        }
    }
    if (m_config.mods == ModPolicy::Enabled) {
        const std::string modsDirectory = executableDirectory + '/' + std::string(kModsDirectory);
        if (fileSystem.exists(modsDirectory)) {
            TESERRA_TRY(mounts.overlay(kModdedMount, modsDirectory));
        }
    }
    if (!m_config.userDataName.empty() && !mounts.isMounted(kUserMount)) {
        // A game that cannot save still runs.
        if (Result<std::string> directory = fileSystem.userDataDirectory(m_config.userDataName); directory) {
            TESERRA_TRY(mounts.mount(kUserMount, *directory));
        } else {
            TESERRA_LOG_WARN(LogCategory::App, "No user:// for saves and settings: {}", directory.error());
        }
    }
    return {};
}

platform::Platform& App::platform() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_platform;
}

assets::AssetRegistry& App::assets() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_assets;
}

JobSystem& App::jobs() {
    // The message is formatted only when the assertion fails, and then m_initError holds the error.
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_jobs;
}

audio::AudioEngine& App::audio() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_audio;
}

assets::MountTable& App::mounts() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_mounts;
}

platform::Window& App::window() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    return *m_window;
}

#if TESERRA_WITH_DEBUG_UI
debugui::DebugUi& App::debugUi() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    TESERRA_ASSERT(m_debugUi != nullptr, "The debug UI is disabled: AppConfig::debugUi.enabled is false");
    return *m_debugUi;
}

debugui::LogConsole& App::logConsole() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    TESERRA_ASSERT(m_logConsole != nullptr, "The debug UI is disabled: AppConfig::debugUi.enabled is false");
    return *m_logConsole;
}

void App::setDebugUiOpen(bool open) {
    if (m_debugUi == nullptr || open == m_debugUiOpen) {
        return;
    }
    m_debugUiOpen = open;
    if (open) {
        // ImGui saw no input while closed: keys and buttons it thinks held are released, and the cursor
        // is where the game's input last saw it.
        m_debugUi->processEvent(platform::FocusChanged{.focused = false});
        m_debugUi->processEvent(platform::FocusChanged{.focused = true});
        m_debugUi->processEvent(platform::MouseMoved{.position = m_input.mousePosition()});
    }
}

bool App::debugUiTakes(const platform::Event& event) {
    if (m_debugUi == nullptr) {
        return false;
    }
    const platform::Key toggleKey = m_config.debugUi.toggleKey;
    if (const auto* key = std::get_if<platform::KeyChanged>(&event);
        key != nullptr && toggleKey != platform::Key::Unknown && key->key == toggleKey) {
        if (key->down && !key->repeat) {
            setDebugUiOpen(!m_debugUiOpen);
            m_dropToggleText = true;
        }
        return true;
    }
    // The text the toggle key typed comes right after its press.
    if (std::exchange(m_dropToggleText, false) && std::holds_alternative<platform::TextEntered>(event)) {
        return true;
    }
    if (!m_debugUiOpen) {
        return false;
    }
    m_debugUi->processEvent(event);
    // As of the debug UI's last frame, like ImGui's own backends. Releases always reach the game, so that
    // nothing it saw pressed stays held.
    const bool mouse = m_debugUi->wantsMouse();
    const bool keyboard = m_debugUi->wantsKeyboard();
    if (const auto* button = std::get_if<platform::MouseButtonChanged>(&event)) {
        return mouse && button->down;
    }
    if (std::holds_alternative<platform::MouseScrolled>(event)) {
        return mouse;
    }
    if (const auto* key = std::get_if<platform::KeyChanged>(&event)) {
        return keyboard && key->down;
    }
    if (std::holds_alternative<platform::TextEntered>(event)) {
        return keyboard;
    }
    return false;
}

void App::beginDebugUiFrame() {
    m_debugUiBuilt = false;
    if (m_debugUi == nullptr || !m_debugUiOpen) {
        return;
    }
    TESERRA_PROFILE_SCOPE("Debug UI begin frame");
    const UVec2 windowSize = m_window->windowSize();
    const UVec2 framebufferSize = m_window->framebufferSize();
    const Vec2 scale =
        windowSize.x != 0 && windowSize.y != 0 ? Vec2(framebufferSize) / Vec2(windowSize) : Vec2{1.0F};
    m_debugUi->beginFrame(Vec2(windowSize), scale, m_frameTimer.deltaSeconds());
}

void App::endDebugUiFrame() {
    if (m_debugUi == nullptr || !m_debugUi->inFrame()) {
        return;
    }
    TESERRA_PROFILE_SCOPE("Debug UI end frame");
    if (m_debugUiOpen) { // the game may have closed it during the frame
        m_debugUi->drawWindows();
    }
    m_debugUi->endFrame();
    m_debugUiBuilt = m_debugUiOpen;
}

void App::renderDebugUi(const renderer::FrameTarget& output, rhi::CommandList& commands) {
    if (!m_debugUiBuilt || m_debugRendererFailed) {
        return;
    }
    if (m_debugRenderer == nullptr) {
        const auto create = [&]() -> Result<void> {
            // ImGui's vertices and indices; a busy debug UI uses a few hundred kilobytes a frame.
            TESERRA_TRY_ASSIGN(
                m_debugRenderer,
                renderer::Renderer::create(*m_device, {.uploadBytesPerFrame = u64{2} * 1024 * 1024}));
            TESERRA_TRY_ASSIGN(std::unique_ptr<debugui::ImGuiPass> pass,
                               debugui::ImGuiPass::create(*m_device));
            m_imguiPass = pass.get();
            m_debugRenderer->addOverlayPass(std::move(pass));
            return {};
        };
        if (Result<void> created = create(); !created) {
            TESERRA_LOG_ERROR(LogCategory::App, "Cannot create the debug UI's renderer: {}", created.error());
            m_debugRenderer.reset();
            m_imguiPass = nullptr;
            m_debugRendererFailed = true;
            return;
        }
    }
    TESERRA_PROFILE_SCOPE("Debug UI");
    m_imguiPass->setDrawData(m_debugUi->drawData());
    m_debugRenderer->renderOverlays(output, commands);
}

void App::drawStatsWindow() {
    const usize count = m_frameTimesRecorded;
    f32 total = 0.0F;
    f32 longest = 0.0F;
    for (usize i = 0; i < count; ++i) {
        total += m_frameTimes[i];
        longest = std::max(longest, m_frameTimes[i]);
    }
    const f32 average = count != 0 ? total / static_cast<f32>(count) : 0.0F;
    ImGui::Text("%.0f FPS (%.2f ms)", static_cast<double>(average > 0.0F ? 1000.0F / average : 0.0F),
                static_cast<double>(average));
    // Oldest first: once the ring is full, the next slot holds the oldest time.
    const int offset = count == kFrameTimeCount ? static_cast<int>(m_frameTimeNext) : 0;
    ImGui::PlotLines("##frame times", m_frameTimes.data(), static_cast<int>(count), offset, "frame ms", 0.0F,
                     std::max(longest * 1.25F, 1000.0F / 30.0F), ImVec2(0.0F, ImGui::GetFontSize() * 4.0F));
    ImGui::Text("Fixed steps this frame: %u", m_lastFixedSteps);
    if (const scene::Scene* active = m_scenes.active()) {
        ImGui::Text("Scene: %.*s, %llu entities", static_cast<int>(active->name().size()),
                    active->name().data(), static_cast<unsigned long long>(active->world().entityCount()));
    } else {
        ImGui::TextUnformatted("Scene: none");
    }
    const UVec2 windowSize = m_window->windowSize();
    const UVec2 framebufferSize = m_window->framebufferSize();
    ImGui::Text("Window %u x %u, framebuffer %u x %u", windowSize.x, windowSize.y, framebufferSize.x,
                framebufferSize.y);
    const char* output = m_audio->output() == audio::Output::Device ? "sound device"
                         : m_config.audio.enabled                   ? "no sound device"
                                                                    : "audio off";
    ImGui::Text("Audio: %u of %u voices, %s", m_audio->voiceCount(), m_audio->maxVoices(), output);
}

// The Display window (#615): the window mode, the monitor and its video mode, and vsync, next to the
// Renderer window. The choices go through Window::setMode() and App::setVsync(), as a game's own menu
// would.
void App::drawDisplayWindow() {
    const std::vector<platform::MonitorInfo> monitors = m_platform->monitors();
    const platform::WindowMode mode = m_window->mode();
    ImGui::SeparatorText("Window");
    const UVec2 size = m_window->windowSize();
    const UVec2 pixels = m_window->framebufferSize();
    ImGui::Text("Size: %u x %u (%u x %u pixels)", size.x, size.y, pixels.x, pixels.y);

    // The monitor and the video mode the next fullscreen switch uses; the window's own monitor until
    // chosen.
    const int onMonitor = static_cast<int>(m_window->monitorIndex());
    const int chosen = m_displayMonitor >= 0 && static_cast<usize>(m_displayMonitor) < monitors.size()
                           ? m_displayMonitor
                           : onMonitor;
    const auto monitorLabel = [&](int index) {
        const auto at = static_cast<usize>(index);
        if (at >= monitors.size()) {
            return std::string("(no monitor)");
        }
        const platform::MonitorInfo& monitor = monitors[at];
        return std::format("{}: {} ({} x {} at {} Hz)", index, monitor.name, monitor.videoMode.size.x,
                           monitor.videoMode.size.y, monitor.videoMode.refreshRate);
    };

    std::optional<platform::WindowMode> wanted;
    if (ImGui::BeginCombo("Mode", std::string(platform::windowModeName(mode)).c_str())) {
        for (const platform::WindowMode candidate :
             {platform::WindowMode::Windowed, platform::WindowMode::Fullscreen,
              platform::WindowMode::ExclusiveFullscreen}) {
            if (ImGui::Selectable(std::string(platform::windowModeName(candidate)).c_str(),
                                  candidate == mode)) {
                wanted = candidate;
            }
        }
        ImGui::EndCombo();
    }
    bool monitorChanged = false;
    if (!monitors.empty() && ImGui::BeginCombo("Monitor", monitorLabel(chosen).c_str())) {
        for (int index = 0; static_cast<usize>(index) < monitors.size(); ++index) {
            if (ImGui::Selectable(monitorLabel(index).c_str(), index == chosen)) {
                m_displayMonitor = index;
                m_displayVideoMode = -1;
                monitorChanged = true;
            }
        }
        ImGui::EndCombo();
    }
    // The video modes of the chosen monitor, for exclusive fullscreen: the monitor's own, or one of its
    // list.
    bool videoModeChanged = false;
    if (!monitors.empty() && static_cast<usize>(chosen) < monitors.size()) {
        const std::vector<platform::VideoMode>& modes = monitors[static_cast<usize>(chosen)].videoModes;
        const auto modeLabel = [&](int index) {
            if (index < 0 || static_cast<usize>(index) >= modes.size()) {
                return std::string("the monitor's current mode");
            }
            const platform::VideoMode& video = modes[static_cast<usize>(index)];
            return std::format("{} x {} at {} Hz", video.size.x, video.size.y, video.refreshRate);
        };
        if (ImGui::BeginCombo("Video mode", modeLabel(m_displayVideoMode).c_str())) {
            if (ImGui::Selectable(modeLabel(-1).c_str(), m_displayVideoMode < 0)) {
                m_displayVideoMode = -1;
                videoModeChanged = true;
            }
            for (int index = 0; static_cast<usize>(index) < modes.size(); ++index) {
                if (ImGui::Selectable(modeLabel(index).c_str(), index == m_displayVideoMode)) {
                    m_displayVideoMode = index;
                    videoModeChanged = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    // A change of the mode, or of the monitor or the video mode while a fullscreen mode is on, is
    // applied.
    if (wanted || ((monitorChanged || videoModeChanged) && mode != platform::WindowMode::Windowed)) {
        platform::WindowModeOptions options;
        if (!monitors.empty()) {
            options.monitor = static_cast<u32>(chosen);
            if (m_displayVideoMode >= 0 && static_cast<usize>(m_displayVideoMode) <
                                               monitors[static_cast<usize>(chosen)].videoModes.size()) {
                options.videoMode =
                    monitors[static_cast<usize>(chosen)].videoModes[static_cast<usize>(m_displayVideoMode)];
            }
        }
        m_window->setMode(wanted.value_or(mode), options);
    }

    ImGui::SeparatorText("Presenting");
    bool vsyncOn = vsync();
    if (ImGui::Checkbox("Vsync", &vsyncOn)) {
        setVsync(vsyncOn);
    }
}

void App::drawRendererWindow() {
    if (m_renderer == nullptr || m_spritePass == nullptr || m_debugPass == nullptr) {
        ImGui::TextWrapped(
            "The App's scene renderer has not drawn: the game renders with a render callback, or "
            "there is no device.");
    } else {
        const renderer::RendererStats& stats = m_renderer->stats();
        ImGui::SeparatorText("Frame");
        ImGui::Text("Views: %u, camera render targets: %u", stats.views, stats.renderTargets);
        ImGui::Text("Scene target: %u x %u", stats.sceneSize.x, stats.sceneSize.y);
        const renderer::SpritePassStats& sprites = m_spritePass->stats();
        ImGui::SeparatorText("Sprite pass");
        ImGui::Text("Sprites: %u in %u batches", sprites.sprites, sprites.batches);
        ImGui::Text("Tilemap chunks: %u", sprites.tilemapChunks);
        ImGui::Text("Meshes: %u", sprites.meshes);
        ImGui::Text("Draw calls: %u", sprites.drawCalls);
        ImGui::Text("Material pipelines: %llu",
                    static_cast<unsigned long long>(m_spritePass->materialPipelineCount()));
        if (scene::Scene* const active = m_scenes.active()) {
            ImGui::SeparatorText("2D lighting");
            const auto* extraction = active->world().tryResource<scene::RenderExtraction>();
            ImGui::Text("Lights: %u drawn, %zu culled", sprites.lights,
                        extraction != nullptr ? extraction->culledLights : 0);
            if (auto* ambient = active->world().tryResource<scene::AmbientLight>()) {
                ImGui::Checkbox("Lighting", &ambient->enabled);
                ImGui::Checkbox("Show light buffer", &ambient->showBuffer);
            }
            if (auto* post = active->world().tryResource<scene::PostProcess>()) {
                ImGui::SeparatorText("Post-processing");
                ImGui::Checkbox("Bloom", &post->bloom.enabled);
                ImGui::Checkbox("Color grade", &post->colorGrade.enabled);
                ImGui::Checkbox("Vignette", &post->vignette.enabled);
                ImGui::Checkbox("Chromatic aberration", &post->aberration.enabled);
                ImGui::Checkbox("Distortion", &post->distortion.enabled);
                ImGui::Checkbox("Color vision", &post->colorVision.enabled);
                if (post->colorVision.enabled) {
                    int kind = static_cast<int>(post->colorVision.kind);
                    ImGui::Combo("Deficiency", &kind, "Protanopia\0Deuteranopia\0Tritanopia\0");
                    post->colorVision.kind = static_cast<renderer::ColorVisionKind>(kind);
                    ImGui::Checkbox("Correct instead of simulate", &post->colorVision.correct);
                    ImGui::SliderFloat("Strength", &post->colorVision.strength, 0.0F, 1.0F);
                }
            }
        }
        const renderer::DebugPassStats& debug = m_debugPass->stats();
        ImGui::SeparatorText("Debug pass");
        ImGui::Text("Lines: %u, draw calls: %u", debug.lines, debug.drawCalls);
    }
    if (m_imguiPass != nullptr) {
        const debugui::ImGuiPassStats& imgui = m_imguiPass->stats();
        ImGui::SeparatorText("Debug UI pass");
        ImGui::Text("Draw calls: %u, vertices: %u, textures: %u", imgui.drawCalls, imgui.vertices,
                    imgui.textures);
    }
}
#endif

rhi::Device& App::device() {
    TESERRA_ASSERT(isInitialized(), "The App failed to initialize: {}", *m_initError);
    TESERRA_ASSERT(m_device != nullptr, "The App has no device: AppConfig::backend is std::nullopt");
    return *m_device;
}

assets::Asset<renderer::Texture> App::promptGlyph(const platform::InputActions& actions,
                                                  platform::ActionId id) {
    const std::string path = platform::promptGlyph(actions, id, m_services);
    if (path.empty() || !m_assets || m_device == nullptr) {
        return {};
    }
    // The file is outside every mount, so the asset is named by a hash of its path, which a virtual path can
    // hold whatever the folders of the service are called.
    const std::string name = std::format("engine://glyphs/{:016x}.png", std::hash<std::string>{}(path));
    rhi::Device& device = *m_device;
    platform::FileSystem& files = m_platform->fileSystem();
    return m_assets->load<renderer::Texture>(name, [&files, &device, &path]() -> Result<renderer::Texture> {
        TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, files.readFile(path));
        TESERRA_TRY_ASSIGN(const assets::ImageData image, assets::decodeImage(bytes));
        return renderer::Texture::create(device, {image.width, image.height}, image.pixels,
                                         rhi::Format::Rgba8Srgb, "Glyph");
    });
}

} // namespace teserra::engine
