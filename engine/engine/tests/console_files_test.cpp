// The console's files (#677): `exec`, the autoexec script, and the variables flagged saved that a game keeps
// in a file between runs.

#include <teserra/core/console.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <memory>
#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::engine;

namespace {

struct Game {
    explicit Game(AppConfig config = {}) {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        files = &platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
        files->addDirectory("/user/game");
        files->addDirectory("/game/assets");
        config.title = "Console files test";
        config.backend = std::nullopt;
        config.maxFrames = 2;
        config.crashReports = false;
        config.mounts = {{.scheme = "user", .directory = "/user/game"},
                         {.scheme = "assets", .directory = "/game/assets"}};
        app = std::make_unique<App>(config, std::move(platform));
        REQUIRE(app->isInitialized());
    }

    test::MemoryFileSystem* files = nullptr;
    std::unique_ptr<App> app;
};

AppConfig withFiles(std::string autoexec, std::string saved) {
    AppConfig config;
    config.autoexecFile = std::move(autoexec);
    config.consoleConfigFile = std::move(saved);
    return config;
}

} // namespace

TEST_CASE("Console: savedVariablesScript has the variables flagged saved, as lines that run back",
          "[core][console]") {
    Console console;
    i32 volume = 7;
    bool shadows = false;
    std::string name = "Ada \"the\" Lovelace";
    f32 cheat = 1.0F;
    i32 temporary = 3;
    console.addVariable("audio.volume", "master volume", volume, 0, 10, {.saved = true});
    console.addVariable("render.shadows", "shadows", shadows, {.saved = true});
    console.addVariable("player.name", "the name", name, {.saved = true});
    console.addVariable("cheat.speed", "a cheat", cheat, 0.0F, 9.0F, {.cheat = true, .saved = true});
    console.addVariable("debug.temp", "not saved", temporary, 0, 9);

    const std::string script = console.savedVariablesScript();
    CHECK(script.find("debug.temp") == std::string::npos);
    CHECK(script.find("cheat.speed") == std::string::npos);
    CHECK(script.find("audio.volume \"7\"\n") != std::string::npos);

    volume = 1;
    shadows = true;
    name.clear();
    CHECK(console.executeScript(script).ok);
    CHECK(volume == 7);
    CHECK_FALSE(shadows);
    CHECK(name == "Ada \"the\" Lovelace");
}

TEST_CASE("Console: undocumented lists what has no help text", "[core][console]") {
    Console console;
    bool flag = false;
    console.addVariable("good", "has help", flag);
    console.addVariable("bad", "", flag);
    CHECK(console.undocumented() == std::vector<std::string>{"bad"});
}

TEST_CASE("App: every command and variable of the console has help text", "[engine][app][console]") {
    Game game;
    CHECK(game.app->console().undocumented().empty());
}

TEST_CASE("App: exec runs a script file from the mounts and reports the lines that failed",
          "[engine][app][console]") {
    Game game;
    i32 lives = 3;
    game.app->console().addVariable("player.lives", "lives left", lives, 0, 9);
    game.files->addTextFile("/game/assets/start.cfg", "player.lives 5\nnothing 1\n# a comment\n");

    const ConsoleResult result = game.app->console().execute("exec assets://start.cfg");
    CHECK_FALSE(result.ok);
    CHECK(result.output.find("line 2: unknown command 'nothing'") != std::string::npos);
    CHECK(lives == 5);

    const ConsoleResult missing = game.app->console().execute("exec assets://nope.cfg");
    CHECK_FALSE(missing.ok);
    CHECK(missing.output.find("cannot read") != std::string::npos);

    game.files->addTextFile("/game/assets/loop.cfg", "exec assets://loop.cfg\n");
    const ConsoleResult loop = game.app->console().execute("exec assets://loop.cfg");
    CHECK_FALSE(loop.ok); // ends at the depth limit instead of running forever
    CHECK(loop.output.find("nested too deep") != std::string::npos);
}

TEST_CASE("App: the autoexec script and the saved variables run before the first frame, --set last",
          "[engine][app][console]") {
    const std::array argv{"game", "--set", "player.lives=9"};
    AppConfig config = withFiles("assets://autoexec.cfg", "user://console.cfg");
    config.args = {static_cast<int>(argv.size()), argv.data()};
    Game game{config};
    game.files->addTextFile("/game/assets/autoexec.cfg", "player.lives 2\naudio.volume 4\n");
    game.files->addTextFile("/user/game/console.cfg", "audio.volume \"8\"\nplayer.lives \"6\"\n");
    i32 lives = 3;
    i32 volume = 5;
    game.app->console().addVariable("player.lives", "lives left", lives, 0, 9);
    game.app->console().addVariable("audio.volume", "master volume", volume, 0, 10, {.saved = true});

    i32 livesInFirstUpdate = 0;
    i32 volumeInFirstUpdate = 0;
    static_cast<void>(game.app->run({.update = [&](App&, f32) {
        livesInFirstUpdate = lives;
        volumeInFirstUpdate = volume;
    }}));
    CHECK(livesInFirstUpdate == 9);  // --set after the saved file after autoexec
    CHECK(volumeInFirstUpdate == 8); // the saved file after autoexec
}

TEST_CASE(
    "App: a missing config file is the first run, and the saved variables are written when the run ends",
    "[engine][app][console]") {
    const test::LogCapture logs;
    Game game{withFiles("assets://autoexec.cfg", "user://console.cfg")};
    CHECK_FALSE(game.files->exists("/user/game/console.cfg"));
    i32 volume = 5;
    bool unsaved = false;
    game.app->console().addVariable("audio.volume", "master volume", volume, 0, 10, {.saved = true});
    game.app->console().addVariable("debug.flag", "not saved", unsaved);

    static_cast<void>(game.app->run({.update = [&](App& app, f32) {
        CHECK(app.console().execute("audio.volume 3").ok);
        CHECK(app.console().execute("debug.flag on").ok);
    }}));
    REQUIRE(game.files->exists("/user/game/console.cfg"));
    const Result<std::vector<std::byte>> bytes = game.app->mounts().readFile("user://console.cfg");
    REQUIRE(bytes.has_value());
    const std::string text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    // The variables flagged saved, sorted: the engine's accessibility settings and the game's own.
    CHECK(text.find("audio.volume \"3\"\n") != std::string::npos);
    CHECK(text.find("access.shake") != std::string::npos);
    CHECK(text.find("debug.flag") == std::string::npos);
}
