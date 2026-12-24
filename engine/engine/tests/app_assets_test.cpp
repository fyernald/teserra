// The App's asset services: mount points from AppConfig::mounts and their defaults, and the asset registry
// with its loaders, unloading at the end of each frame.

#include <teserra/assets/image.hpp>
#include <teserra/assets/pack_file.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::engine;
using Catch::Matchers::ContainsSubstring;

namespace {

using AddFiles = std::function<void(test::MemoryFileSystem&)>;

// An App on a headless platform whose files are in memory, with the executable in /game; without a device
// unless `backend` is given.
struct AssetsApp {
    explicit AssetsApp(std::vector<AssetMount> mounts, const AddFiles& addFiles = {},
                       std::optional<rhi::Backend> backend = std::nullopt)
        : AssetsApp(std::move(mounts), std::make_unique<test::HeadlessPlatform>(), addFiles, backend) {}

    AssetsApp(std::vector<AssetMount> mounts, std::unique_ptr<test::HeadlessPlatform> platform,
              const AddFiles& addFiles, std::optional<rhi::Backend> backend)
        : files(platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"))),
          app(config(std::move(mounts), files, addFiles, backend), std::move(platform)) {}

    test::MemoryFileSystem& files;
    App app;

private:
    static AppConfig config(std::vector<AssetMount> mounts, test::MemoryFileSystem& files,
                            const AddFiles& addFiles, std::optional<rhi::Backend> backend) {
        if (addFiles) {
            addFiles(files);
        }
        return {.title = "Assets test", .backend = backend, .mounts = std::move(mounts)};
    }
};

// A 1 x 1 opaque red PNG.
std::vector<std::byte> redPng() {
    constexpr std::array<u8, 4> kRed{255, 0, 0, 255};
    return test::writePng(1, 1, test::PngColor::Rgba, kRed);
}

// A pack at `path` with one file, `name`, holding `text`.
void addPack(test::MemoryFileSystem& files, const std::string& path, const std::string& name,
             std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    const std::array inputs{assets::PackInput{.path = name, .bytes = bytes, .compress = false}};
    const Result<std::vector<std::byte>> pack = assets::writePack(inputs);
    REQUIRE(pack.has_value());
    files.addFile(path, *pack);
}

std::vector<std::byte> bytesOf(std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}

} // namespace

TEST_CASE("App: mounts assets:// and engine:// next to the executable by default", "[engine][app][assets]") {
    AssetsApp fixture{{}};

    REQUIRE(fixture.app.isInitialized());
    assets::MountTable& mounts = fixture.app.mounts();
    CHECK(mounts.size() == 2);
    CHECK(mounts.directory("assets") == "/game/assets");
    CHECK(mounts.directory("engine") == "/game/engine");
    CHECK(&mounts.fileSystem() == &fixture.files);
    // The default directories may be missing: a game without files still starts.
    CHECK_FALSE(fixture.files.exists("/game/assets"));
}

TEST_CASE("App: reads files through its mounts", "[engine][app][assets]") {
    AssetsApp fixture{
        {}, [](test::MemoryFileSystem& files) { files.addTextFile("/game/assets/hero.png", "PNG"); }};

    REQUIRE(fixture.app.isInitialized());
    const Result<std::vector<std::byte>> bytes = fixture.app.mounts().readFile("assets://hero.png");
    REQUIRE(bytes.has_value());
    CHECK(bytes->size() == 3);
}

TEST_CASE("App: AppConfig::mounts adds schemes and replaces defaults", "[engine][app][assets]") {
    AssetsApp fixture{{{.scheme = "assets", .directory = "data"},
                       {.scheme = "mods", .directory = "/home/player/mods"},
                       {.scheme = "dlc", .directory = R"(C:\Games\Dlc)"}},
                      [](test::MemoryFileSystem& files) {
                          files.addDirectory("/game/data");
                          files.addDirectory("/home/player/mods");
                          files.addDirectory(R"(C:\Games\Dlc)");
                      }};

    REQUIRE(fixture.app.isInitialized());
    assets::MountTable& mounts = fixture.app.mounts();
    CHECK(mounts.size() == 4);
    // Relative directories are relative to the executable's, not the working directory.
    CHECK(mounts.directory("assets") == "/game/data");
    CHECK(mounts.directory("mods") == "/home/player/mods");
    CHECK(mounts.directory("dlc") == "C:/Games/Dlc");
    CHECK(mounts.directory("engine") == "/game/engine");
}

TEST_CASE("App: userDataName mounts user:// in the user's data directory", "[engine][app][assets]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));

    SECTION("not set: nothing is mounted and no folder is made") {
        App app{{.title = "User test", .backend = std::nullopt}, std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK_FALSE(app.mounts().directory("user").has_value());
        CHECK_FALSE(files.exists("/user"));
    }
    SECTION("set: user:// is the folder of the game, which can be written") {
        App app{
            {.title = "User test", .backend = std::nullopt, .userDataName = "lantern", .crashReports = false},
            std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK(app.mounts().directory("user") == "/user/lantern");
        CHECK(app.mounts().size() == 3);
        const std::vector<std::byte> bytes{std::byte{1}};
        REQUIRE(app.mounts().writeFile("user://save.json", bytes).has_value());
        CHECK(files.exists("/user/lantern/save.json"));
    }
    SECTION("a user mount of AppConfig::mounts replaces it") {
        files.addDirectory("/tmp/test");
        App app{{.title = "User test",
                 .backend = std::nullopt,
                 .mounts = {{.scheme = "user", .directory = "/tmp/test"}},
                 .userDataName = "lantern",
                 .crashReports = false},
                std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK(app.mounts().directory("user") == "/tmp/test");
        CHECK_FALSE(files.exists("/user"));
    }
}

TEST_CASE("App: crash reports go to the crashes folder of user://", "[engine][app][crash]") {
    // The crash handler writes real files, so this uses a real folder, not the in-memory file system.
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "teserra_app_crash_reports_test";
    std::filesystem::remove_all(root);
    const auto user = root / "user";
    const auto userMount = std::vector<AssetMount>{{.scheme = "user", .directory = user.generic_string()}};
    std::filesystem::create_directories(user);

    SECTION("with a user mount the folder is made") {
        App app{{.title = "Crash test", .backend = std::nullopt, .mounts = userMount},
                std::make_unique<test::HeadlessPlatform>()};
        REQUIRE(app.isInitialized());
        CHECK(std::filesystem::is_directory(user / "crashes"));
    }
    SECTION("crashReports = false makes no folder") {
        App app{{.title = "Crash test", .backend = std::nullopt, .mounts = userMount, .crashReports = false},
                std::make_unique<test::HeadlessPlatform>()};
        REQUIRE(app.isInitialized());
        CHECK_FALSE(std::filesystem::exists(user / "crashes"));
    }
    SECTION("without a user mount nothing is installed and the App still starts") {
        App app{{.title = "Crash test", .backend = std::nullopt}, std::make_unique<test::HeadlessPlatform>()};
        REQUIRE(app.isInitialized());
        CHECK_FALSE(std::filesystem::exists(root / "crashes"));
    }
    std::filesystem::remove_all(root);
}

TEST_CASE("App: the crash session says what ran, and is gone after a normal exit", "[engine][app][crash]") {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "teserra_app_crash_session_test";
    std::filesystem::remove_all(root);
    const auto user = root / "user";
    std::filesystem::create_directories(user);

    // The session file of this process: "session-<process id>.txt" in the crashes folder.
    const auto sessionFile = [&]() -> std::filesystem::path {
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(user / "crashes", error)) {
            if (entry.path().filename().string().starts_with("session-")) {
                return entry.path();
            }
        }
        return {};
    };
    const auto readFile = [](const std::filesystem::path& file) {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    };

    {
        App app{{.title = "Crash session test",
                 .backend = rhi::Backend::Null,
                 .mounts = {{.scheme = "user", .directory = user.generic_string()}}},
                std::make_unique<test::HeadlessPlatform>()};
        REQUIRE(app.isInitialized());

        const std::filesystem::path file = sessionFile();
        REQUIRE_FALSE(file.empty());
        const std::string text = readFile(file);
        CHECK_THAT(text, ContainsSubstring("game: Crash session test\n"));
        CHECK_THAT(text, ContainsSubstring("engine: "));
        CHECK_THAT(text, ContainsSubstring("machine: "));
        CHECK_THAT(text, ContainsSubstring("backend: Null\n"));
        CHECK_THAT(text, ContainsSubstring("gpu: Null device\n"));
    }
    CHECK(sessionFile().empty());
    std::filesystem::remove_all(root);
}

TEST_CASE("App: a crash of an earlier run is bundled and logged at start", "[engine][app][crash]") {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "teserra_app_crash_bundle_test";
    std::filesystem::remove_all(root);
    const auto user = root / "user";
    const auto crashes = user / "crashes";
    std::filesystem::create_directories(crashes);
    std::ofstream(crashes / "crash-20261211-014500-4242.dmp", std::ios::binary) << "dump";
    std::ofstream(crashes / "session-4242.txt", std::ios::binary) << "game: Earlier run\n";

    const test::LogCapture log;
    {
        App app{{.title = "Crash bundle test",
                 .backend = std::nullopt,
                 .mounts = {{.scheme = "user", .directory = user.generic_string()}}},
                std::make_unique<test::HeadlessPlatform>()};
        REQUIRE(app.isInitialized());
    }

    const auto bundle = crashes / "pending" / "crash-20261211-014500-4242";
    CHECK(std::filesystem::exists(bundle / "report.dmp"));
    CHECK(std::filesystem::exists(bundle / "session.txt"));
    CHECK_FALSE(std::filesystem::exists(crashes / "crash-20261211-014500-4242.dmp"));
    const auto warned = std::ranges::any_of(log.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn &&
               record.message.find("crashed in an earlier run") != std::string::npos &&
               record.message.find("crash-20261211-014500-4242") != std::string::npos;
    });
    CHECK(warned);
    std::filesystem::remove_all(root);
}

TEST_CASE("App: a pack next to the executable is the source of its scheme", "[engine][app][assets][pack]") {
    AssetsApp fixture{{}, [](test::MemoryFileSystem& files) {
                          addPack(files, "/game/assets.tpak", "hero.png", "packed");
                          files.addTextFile("/game/assets/hero.png", "loose");
                          files.addTextFile("/game/assets/coin.png", "loose");
                          files.addTextFile("/game/engine/font.tfont", "loose");
                      }};

    REQUIRE(fixture.app.isInitialized());
    assets::MountTable& mounts = fixture.app.mounts();
    // The pack, not the loose files; engine:// has no pack, so it reads its directory.
    CHECK(mounts.readFile("assets://hero.png") == bytesOf("packed"));
    CHECK(mounts.readFile("assets://coin.png").error().code == ErrorCode::NotFound);
    CHECK_FALSE(mounts.directory("assets").has_value());
    CHECK(mounts.readFile("engine://font.tfont") == bytesOf("loose"));
    CHECK(mounts.directory("engine") == "/game/engine");
}

TEST_CASE("App: a pack next to its folder is read and the folder is warned about",
          "[engine][app][assets][pack]") {
    const test::LogCapture logs;
    AssetsApp fixture{{}, [](test::MemoryFileSystem& files) {
                          addPack(files, "/game/assets.tpak", "hero.png", "packed");
                          addPack(files, "/game/engine.tpak", "font.tfont", "packed");
                          files.addTextFile("/game/assets/hero.png", "loose");
                      }};

    REQUIRE(fixture.app.isInitialized());
    CHECK(fixture.app.mounts().readFile("assets://hero.png") == bytesOf("packed"));
    const auto warnings = std::ranges::count_if(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.category == LogCategory::App &&
               record.message.find("'/game/assets.tpak'") != std::string::npos &&
               record.message.find("'/game/assets'") != std::string::npos;
    });
    // engine.tpak has no engine folder beside it, so only assets:// is warned about.
    CHECK(warnings == 1);
}

TEST_CASE("App: AppConfig::mounts can name a pack", "[engine][app][assets][pack]") {
    AssetsApp fixture{{{.scheme = "assets", .directory = "data/level.TPAK"}},
                      [](test::MemoryFileSystem& files) {
                          addPack(files, "/game/data/level.TPAK", "map.tmj", "map");
                          // Not read: a listed mount replaces the default.
                          addPack(files, "/game/assets.tpak", "other.tmj", "other");
                      }};

    REQUIRE(fixture.app.isInitialized());
    CHECK(fixture.app.mounts().readFile("assets://map.tmj") == bytesOf("map"));
    CHECK(fixture.app.mounts().readFile("assets://other.tmj").error().code == ErrorCode::NotFound);
}

TEST_CASE("App: a listed pack that is missing or damaged fails initialization",
          "[engine][app][assets][pack]") {
    SECTION("missing") {
        AssetsApp fixture{{{.scheme = "assets", .directory = "data.tpak"}}};

        REQUIRE_FALSE(fixture.app.isInitialized());
        CHECK(fixture.app.initError()->code == ErrorCode::NotFound);
        CHECK_THAT(fixture.app.initError()->message, ContainsSubstring("/game/data.tpak"));
    }
    SECTION("damaged") {
        AssetsApp fixture{{{.scheme = "assets", .directory = "data.tpak"}},
                          [](test::MemoryFileSystem& files) { files.addTextFile("/game/data.tpak", "no"); }};

        REQUIRE_FALSE(fixture.app.isInitialized());
        CHECK(fixture.app.initError()->code == ErrorCode::InvalidData);
        CHECK_THAT(fixture.app.initError()->message, ContainsSubstring("/game/data.tpak"));
    }
}

TEST_CASE("App: mods are read over assets:// only when the game enables them",
          "[engine][app][assets][pack]") {
    const AddFiles addFiles = [](test::MemoryFileSystem& files) {
        addPack(files, "/game/assets.tpak", "hero.png", "packed");
        addPack(files, "/game/engine.tpak", "font.tfont", "packed");
        files.addTextFile("/game/mods/hero.png", "mod");
        files.addTextFile("/game/mods/hat.png", "mod");
        files.addTextFile("/game/mods/font.tfont", "mod");
    };

    SECTION("disabled by default: the mods folder is never read") {
        AssetsApp fixture{{}, addFiles};

        REQUIRE(fixture.app.isInitialized());
        CHECK(fixture.app.mounts().readFile("assets://hero.png") == bytesOf("packed"));
        CHECK(fixture.app.mounts().readFile("assets://hat.png").error().code == ErrorCode::NotFound);
    }
    SECTION("enabled: a mod replaces a file and adds one, and engine:// is left alone") {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        test::MemoryFileSystem& files =
            platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
        addFiles(files);
        App app{{.title = "Mods test", .backend = std::nullopt, .mods = ModPolicy::Enabled},
                std::move(platform)};

        REQUIRE(app.isInitialized());
        CHECK(app.mounts().readFile("assets://hero.png") == bytesOf("mod"));
        CHECK(app.mounts().readFile("assets://hat.png") == bytesOf("mod"));
        CHECK(app.mounts().readFile("engine://font.tfont") == bytesOf("packed"));
    }
    SECTION("enabled without a mods folder: nothing changes") {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        test::MemoryFileSystem& files =
            platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
        addPack(files, "/game/assets.tpak", "hero.png", "packed");
        App app{{.title = "Mods test", .backend = std::nullopt, .mods = ModPolicy::Enabled},
                std::move(platform)};

        REQUIRE(app.isInitialized());
        CHECK(app.mounts().readFile("assets://hero.png") == bytesOf("packed"));
    }
}

TEST_CASE("App: a listed directory that does not exist fails initialization", "[engine][app][assets]") {
    AssetsApp fixture{{{.scheme = "assets", .directory = "data"}}};

    REQUIRE_FALSE(fixture.app.isInitialized());
    CHECK(fixture.app.initError()->code == ErrorCode::NotFound);
    CHECK_THAT(fixture.app.initError()->message, ContainsSubstring("/game/data"));
    CHECK_THAT(fixture.app.initError()->message, ContainsSubstring("assets://"));
    CHECK(fixture.app.run() == 1);
}

TEST_CASE("App: an invalid or repeated mount fails initialization", "[engine][app][assets]") {
    const auto addData = [](test::MemoryFileSystem& files) { files.addDirectory("/game/data"); };

    SECTION("an invalid scheme") {
        AssetsApp fixture{{{.scheme = "my assets", .directory = "data"}}, addData};
        REQUIRE_FALSE(fixture.app.isInitialized());
        CHECK(fixture.app.initError()->code == ErrorCode::InvalidArgument);
    }
    SECTION("an empty directory") {
        AssetsApp fixture{{{.scheme = "assets", .directory = ""}}, addData};
        REQUIRE_FALSE(fixture.app.isInitialized());
        CHECK(fixture.app.initError()->code == ErrorCode::InvalidArgument);
    }
    SECTION("a scheme listed twice") {
        AssetsApp fixture{
            {{.scheme = "assets", .directory = "data"}, {.scheme = "Assets", .directory = "data"}}, addData};
        REQUIRE_FALSE(fixture.app.isInitialized());
        CHECK(fixture.app.initError()->code == ErrorCode::AlreadyExists);
    }
}

TEST_CASE("App: assets() loads images through the mounts", "[engine][app][assets]") {
    AssetsApp fixture{{}, [](test::MemoryFileSystem& files) {
                          files.addFile("/game/assets/hero.png", redPng());
                          files.addFile("/game/assets/coin.png", redPng());
                      }};
    REQUIRE(fixture.app.isInitialized());

    const assets::Asset<assets::ImageData> hero =
        fixture.app.assets().load<assets::ImageData>("assets://hero.png");

    REQUIRE(hero.isReady());
    CHECK(hero.get().width == 1);
    // Without a device, there is no texture loader.
    const assets::Asset<renderer::Texture> coin =
        fixture.app.assets().load<renderer::Texture>("assets://coin.png");
    CHECK_FALSE(coin.isReady());
}

TEST_CASE("App: frames finish the assets loaded in the background, with and without workers",
          "[engine][app][assets][async]") {
    const std::optional<u32> workers = GENERATE(std::optional<u32>{}, std::optional<u32>{0U});
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    const std::array<u8, 4> pixel{10, 20, 30, 255};
    files.addFile("/game/assets/hero.png", test::writePng(1, 1, test::PngColor::Rgba, pixel));
    AppConfig config;
    config.backend = std::nullopt;
    config.workerThreads = workers;
    App app(config, std::move(platform));
    REQUIRE(app.isInitialized());

    const assets::Asset<assets::ImageData> hero =
        app.assets().loadAsync<assets::ImageData>("assets://hero.png");
    const auto start = std::chrono::steady_clock::now();
    static_cast<void>(app.run({.update = [&](App& running, f32 /*dt*/) {
        if (hero.isReady() || std::chrono::steady_clock::now() - start > std::chrono::seconds{20}) {
            running.quit();
        }
    }}));
    REQUIRE(hero.isLoaded());
    CHECK(hero.get().width == 1);
}

TEST_CASE("App: with a device, assets() loads textures", "[engine][app][assets]") {
    AssetsApp fixture{{},
                      [](test::MemoryFileSystem& files) { files.addFile("/game/assets/hero.png", redPng()); },
                      rhi::Backend::Null};
    REQUIRE(fixture.app.isInitialized());

    const assets::Asset<renderer::Texture> hero =
        fixture.app.assets().load<renderer::Texture>("assets://hero.png");

    REQUIRE(hero.isReady());
    CHECK(hero.get().size() == UVec2{1, 1});
    const auto& device = static_cast<rhi::null::NullDevice&>(fixture.app.device());
    CHECK(device.texture(hero.get().handle()) != nullptr);
}

TEST_CASE("App: assets nothing refers to are unloaded at the end of the frame", "[engine][app][assets]") {
    AssetsApp fixture{
        {}, [](test::MemoryFileSystem& files) { files.addFile("/game/assets/hero.png", redPng()); }};
    REQUIRE(fixture.app.isInitialized());
    // What the engine keeps loaded for itself (its UI theme) stays; the game's image comes and goes.
    const usize engine = fixture.app.assets().size();
    std::vector<usize> sizes;
    assets::Asset<assets::ImageData> hero;

    const int exitCode = fixture.app.run({.update = [&](App& app, f32) {
        sizes.push_back(app.assets().size());
        if (app.frameCount() == 0) {
            hero = app.assets().load<assets::ImageData>("assets://hero.png");
        } else if (app.frameCount() == 1) {
            hero = {};
            CHECK(app.assets().size() == engine + 1); // unloaded when this frame ends, not at once
        } else {
            app.quit();
        }
    }});

    CHECK(exitCode == 0);
    CHECK(sizes == std::vector<usize>{engine, engine + 1, engine});
}

TEST_CASE("App: a missing texture shows the fallback and logs exactly one error", "[engine][app][assets]") {
    AssetsApp fixture{{}, {}, rhi::Backend::Null};
    REQUIRE(fixture.app.isInitialized());
    const test::LogCapture logs;
    assets::Asset<renderer::Texture> hero;
    int fallbackFrames = 0;

    const int exitCode = fixture.app.run({.update = [&](App& app, f32) {
        if (app.frameCount() == 0) {
            hero = app.assets().load<renderer::Texture>("assets://hero.png");
        }
        if (hero.isFallback() && hero.get().size() == UVec2{renderer::kFallbackTextureSize}) {
            ++fallbackFrames;
        }
        if (app.frameCount() == 2) {
            app.quit();
        }
    }});
    hero = {};

    CHECK(exitCode == 0);
    CHECK(fallbackFrames == 3);
    const auto errors = std::ranges::count_if(
        logs.records(), [](const test::CapturedLog& record) { return record.level >= LogLevel::Error; });
    CHECK(errors == 1);
}

namespace {

// Runs an App on the null device, 100 ms per frame, that loads assets://hero.png on its first frame and
// overwrites the file with a blue one on its second; returns the frame on which the texture's version went
// up (0: never in 20 frames).
u64 frameOfReload(HotReloadSettings hotReload, CommandLine args = {}) {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({std::chrono::milliseconds{100}});
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addFile("/game/assets/hero.png", redPng());
    App app({.title = "Hot reload test", .backend = rhi::Backend::Null, .hotReload = hotReload, .args = args},
            std::move(platform));
    REQUIRE(app.isInitialized());
    assets::Asset<renderer::Texture> hero;
    u64 reloadedOn = 0;
    const int exitCode = app.run({.update = [&](App& self, f32) {
        if (self.frameCount() == 0) {
            hero = self.assets().load<renderer::Texture>("assets://hero.png");
        } else if (self.frameCount() == 1) {
            constexpr std::array<u8, 4> kBlue{0, 0, 255, 255};
            files.addFile("/game/assets/hero.png", test::writePng(1, 1, test::PngColor::Rgba, kBlue));
        } else if (reloadedOn == 0 && hero.version() == 1) {
            reloadedOn = self.frameCount();
            const auto& device = static_cast<const rhi::null::NullDevice&>(self.device());
            CHECK(device.textureData(hero.get().handle())[2] == std::byte{255});
        }
        if (self.frameCount() == 20) {
            self.quit();
        }
    }});
    CHECK(exitCode == 0);
    hero = {};
    return reloadedOn;
}

} // namespace

TEST_CASE("App: hot reload shows an edited texture within a second", "[engine][app][assets][hot_reload]") {
    // Checked every 250 ms, read once unchanged for one more check: at most 0.5 s plus a frame.
    const u64 frame = frameOfReload({.enabled = true});
    CHECK(frame >= 3);
    CHECK(frame <= 1 + 6);
}

TEST_CASE("App: hot reload is off when disabled, and --hot-reload turns it on",
          "[engine][app][assets][hot_reload]") {
    CHECK(frameOfReload({.enabled = false}) == 0);
    const std::array<const char*, 2> argv{"game", "--hot-reload"};
    CHECK(frameOfReload({.enabled = false}, {.argc = 2, .argv = argv.data()}) != 0);
}
