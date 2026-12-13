// Saved display settings (#615): the file as JSON, a bad member that does not spoil the others, a corrupt or
// foreign file that leaves the defaults, and the App applying the file before the window exists and saving it
// when the run ends.

#include <teserra/engine/display_settings.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

using namespace teserra;
using namespace teserra::engine;
using platform::VideoMode;
using platform::WindowMode;

namespace {

// The settings of `json`, a whole file's object, over the defaults.
DisplaySettingsRead readText(std::string_view json, const DisplaySettings& base = {}) {
    const Result<assets::JsonDocument> document = assets::JsonDocument::parse(json);
    REQUIRE(document.has_value());
    return readDisplaySettings(document->root(), base);
}

struct Files {
    Files() {
        files.addDirectory("/user/game");
        REQUIRE(mounts.mount("user", "/user/game"));
    }

    void write(std::string_view text) {
        REQUIRE(mounts.writeFile("user://display.json", std::as_bytes(std::span(text))).has_value());
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    assets::SaveData file{mounts, "user://display.json"};
};

} // namespace

TEST_CASE("DisplaySettings: the mode is written and read as text", "[engine][display_settings]") {
    for (const WindowMode mode :
         {WindowMode::Windowed, WindowMode::Fullscreen, WindowMode::ExclusiveFullscreen}) {
        CHECK(displayModeFromText(displayModeToText(mode)) == mode);
    }
    CHECK(displayModeToText(WindowMode::ExclusiveFullscreen) == "exclusive");
    CHECK_FALSE(displayModeFromText("borderless").has_value());
    CHECK_FALSE(displayModeFromText("").has_value());
}

TEST_CASE("DisplaySettings: a file reads over the defaults, member by member", "[engine][display_settings]") {
    const DisplaySettingsRead all = readText(R"({"version": 1, "mode": "exclusive", "monitor": 1,
        "videoMode": {"width": 1920, "height": 1080, "refreshRate": 144}, "vsync": false,
        "windowSize": {"width": 1600, "height": 900}})");
    CHECK(all.skipped == 0);
    CHECK(all.settings == DisplaySettings{.mode = WindowMode::ExclusiveFullscreen,
                                          .monitor = 1,
                                          .videoMode = {.size = {1920, 1080}, .refreshRate = 144},
                                          .vsync = false,
                                          .windowSize = {1600, 900}});

    // A member that is not there keeps the value of the base; the others are read.
    const DisplaySettings base{.mode = WindowMode::Fullscreen, .vsync = true, .windowSize = {1280, 720}};
    const DisplaySettingsRead partial = readText(R"({"version": 1, "vsync": false})", base);
    CHECK(partial.skipped == 0);
    CHECK(partial.settings.mode == WindowMode::Fullscreen);
    CHECK_FALSE(partial.settings.vsync);
    CHECK(partial.settings.windowSize == UVec2{1280, 720});
}

TEST_CASE("DisplaySettings: a member that cannot be used is skipped and the rest still applies",
          "[engine][display_settings]") {
    const DisplaySettings base{.vsync = true, .windowSize = {1280, 720}};
    const DisplaySettingsRead read = readText(R"({"version": 1,
        "mode": "borderless", "monitor": -1, "vsync": "yes",
        "videoMode": {"width": 0, "height": 1080, "refreshRate": 60},
        "windowSize": {"width": 99999, "height": 900}})",
                                              base);
    CHECK(read.skipped == 5);
    CHECK(read.settings == base);

    const DisplaySettingsRead mixed =
        readText(R"({"version": 1, "mode": "fullscreen", "monitor": "second", "windowSize": [1, 2]})", base);
    CHECK(mixed.skipped == 2);
    CHECK(mixed.settings.mode == WindowMode::Fullscreen);
    CHECK_FALSE(mixed.settings.monitor.has_value());
    CHECK(mixed.settings.windowSize == base.windowSize);

    // Not an object: nothing to read.
    const Result<assets::JsonDocument> list = assets::JsonDocument::parse("[1, 2]");
    REQUIRE(list.has_value());
    CHECK(readDisplaySettings(list->root(), base).settings == base);
}

TEST_CASE("DisplaySettings: settings survive a save and a load", "[engine][display_settings]") {
    Files storage;
    const DisplaySettings settings{.mode = WindowMode::ExclusiveFullscreen,
                                   .monitor = 2,
                                   .videoMode = {.size = {2560, 1440}, .refreshRate = 165},
                                   .vsync = false,
                                   .windowSize = {1366, 768}};
    REQUIRE(saveDisplaySettings(settings, storage.file).has_value());
    const std::optional<DisplaySettingsRead> found = loadDisplaySettings(storage.file);
    REQUIRE(found.has_value());
    const DisplaySettingsRead loaded = found.value_or(DisplaySettingsRead{});
    CHECK(loaded.settings == settings);
    CHECK(loaded.skipped == 0);

    // A windowed game writes no monitor and no video mode, and reads the defaults for them.
    const DisplaySettings windowed{.vsync = true, .windowSize = {800, 600}};
    REQUIRE(saveDisplaySettings(windowed, storage.file).has_value());
    CHECK(loadDisplaySettings(storage.file).value_or(DisplaySettingsRead{}).settings == windowed);
}

TEST_CASE("DisplaySettings: a missing, corrupt or foreign file leaves the defaults",
          "[engine][display_settings]") {
    const test::LogCapture logs;
    Files storage;
    CHECK_FALSE(loadDisplaySettings(storage.file).has_value()); // the first run

    storage.write("{not json");
    CHECK_FALSE(loadDisplaySettings(storage.file).has_value());
    CHECK(storage.files.exists("/user/game/display.json.bad")); // kept for the player to recover

    const assets::SaveData future{storage.mounts, "user://display.json"};
    REQUIRE(future
                .save(kDisplaySettingsVersion + 1,
                      [](assets::JsonWriter& json) { json.key("mode").string("fullscreen"); })
                .has_value());
    CHECK_FALSE(loadDisplaySettings(storage.file).has_value()); // another version
}

TEST_CASE("App: the display settings file is applied before the window is created",
          "[engine][app][display]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addDirectory("/user/game");
    const std::string saved = R"({"version": 1, "mode": "fullscreen", "vsync": false,
        "windowSize": {"width": 1000, "height": 600}})";
    files.addTextFile("/user/game/display.json", saved);

    AppConfig config{.title = "Display test",
                     .windowSize = {1280, 720},
                     .backend = std::nullopt,
                     .maxFrames = 2,
                     .mounts = {{.scheme = "user", .directory = "/user/game"}},
                     .crashReports = false,
                     .displaySettingsFile = "user://display.json"};
    SECTION("the file replaces the config") {
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK(headless.lastWindowDesc().mode == WindowMode::Fullscreen);
        CHECK(headless.lastWindowDesc().size == UVec2{1000, 600});
        CHECK_FALSE(app.vsync());
    }
    SECTION("--fullscreen on the command line wins for the window mode only") {
        files.addTextFile("/user/game/display.json", R"({"version": 1, "mode": "windowed", "vsync": false})");
        const std::array argv{"game", "--fullscreen"};
        config.args = {static_cast<int>(argv.size()), argv.data()};
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK(headless.lastWindowDesc().mode == WindowMode::Fullscreen);
        CHECK_FALSE(app.vsync()); // the rest of the file applies
    }
    SECTION("a corrupt file leaves the config as it is") {
        const test::LogCapture logs;
        files.addTextFile("/user/game/display.json", "{oops");
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        CHECK(headless.lastWindowDesc().mode == WindowMode::Windowed);
        CHECK(headless.lastWindowDesc().size == UVec2{1280, 720});
        CHECK(app.vsync());
    }
}

TEST_CASE("App: the display settings are saved when the run ends", "[engine][app][display]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addDirectory("/user/game");
    AppConfig config{.title = "Display test",
                     .windowSize = {640, 360},
                     .vsync = false,
                     .backend = std::nullopt,
                     .maxFrames = 2,
                     .mounts = {{.scheme = "user", .directory = "/user/game"}},
                     .crashReports = false,
                     .displaySettingsFile = "user://display.json"};

    SECTION("by default") {
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        static_cast<void>(app.run({}));
        const std::optional<DisplaySettingsRead> found =
            loadDisplaySettings(assets::SaveData{app.mounts(), "user://display.json"});
        REQUIRE(found.has_value());
        const DisplaySettings saved = found.value_or(DisplaySettingsRead{}).settings;
        CHECK(saved.mode == WindowMode::Windowed);
        CHECK_FALSE(saved.vsync);
        CHECK(saved.windowSize == UVec2{640, 360});
    }
    SECTION("not with saveDisplaySettingsOnExit off, but when asked to") {
        config.saveDisplaySettingsOnExit = false;
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        static_cast<void>(app.run({}));
        CHECK_FALSE(files.exists("/user/game/display.json"));
        REQUIRE(app.saveDisplaySettings().has_value());
        CHECK(files.exists("/user/game/display.json"));
    }
    SECTION("without a file it fails and writes nothing") {
        config.displaySettingsFile.clear();
        App app{config, std::move(platform)};
        REQUIRE(app.isInitialized());
        static_cast<void>(app.run({}));
        CHECK_FALSE(app.saveDisplaySettings().has_value());
        CHECK_FALSE(files.exists("/user/game/display.json"));
    }
}

TEST_CASE("App: applyDisplaySettings sets vsync and leaves out a monitor that is not there",
          "[engine][app][display]") {
    const test::LogCapture logs;
    AppConfig config{.title = "Display test", .backend = std::nullopt, .crashReports = false};
    App app{config, std::make_unique<test::HeadlessPlatform>()};
    REQUIRE(app.isInitialized());
    CHECK(app.displaySettings().vsync);

    app.applyDisplaySettings({.mode = WindowMode::Fullscreen, .monitor = 7, .vsync = false});
    CHECK_FALSE(app.vsync());
    CHECK_FALSE(app.displaySettings().vsync);
    const bool warned = std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.message.find("Monitor 7 does not exist") != std::string::npos;
    });
    CHECK(warned);
}
