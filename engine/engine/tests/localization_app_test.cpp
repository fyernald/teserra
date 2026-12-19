// The App and localized text (#689): language files load at start, a LocalizedText shows its key in the
// language in use, and `game.language` switches every text of the scene while the game runs.

#include <teserra/engine/app.hpp>
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::engine;
using namespace teserra::scene;

namespace {

constexpr std::string_view kEnglish = R"({"version": 1, "language": "en", "strings": {
  "menu.play": "Play", "hello": "Hello, {name}!", "items": {"one": "{count} item", "other": "{count} items"}}})";
constexpr std::string_view kFrench = R"({"version": 1, "language": "fr", "strings": {
  "menu.play": "Jouer", "hello": "Bonjour, {name} !", "items": {"one": "{count} objet", "other": "{count} objets"}}})";

struct Game {
    explicit Game(AppConfig config = {}) {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        platform->setFrameTimes({std::chrono::milliseconds{100}});
        files = &platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
        files->addTextFile("/game/assets/lang/en.tlang", kEnglish);
        files->addTextFile("/game/assets/lang/fr.tlang", kFrench);
        config.title = "Localization test";
        config.backend = rhi::Backend::Null;
        config.maxFrames = config.maxFrames != 0 ? config.maxFrames : 6;
        config.crashReports = false;
        config.languageFiles = {"assets://lang/en.tlang", "assets://lang/fr.tlang",
                                "assets://lang/missing.tlang"};
        app = std::make_unique<App>(config, std::move(platform));
        REQUIRE(app->isInitialized());
    }

    test::MemoryFileSystem* files = nullptr;
    std::unique_ptr<App> app;
};

} // namespace

TEST_CASE("App: language files load, and a LocalizedText shows its key in the language in use",
          "[engine][app][localization]") {
    const test::LogCapture logs; // the missing file is a warning
    AppConfig config;
    config.language = "fr";
    Game game{config};
    CHECK(game.app->localizer().languages() == std::vector<std::string>{"en", "fr"});
    CHECK(game.app->localizer().language() == "fr");

    Scene& level = game.app->scenes().create("level");
    game.app->scenes().switchTo(level);
    const ecs::Entity title = level.spawn();
    level.add<Text>(title);
    level.add<LocalizedText>(title, LocalizedText{.key = "menu.play"});
    const ecs::Entity greeting = level.spawn();
    level.add<Text>(greeting);
    level.add<LocalizedText>(greeting, LocalizedText{.key = "hello"});
    level.world().get<LocalizedText>(greeting).setArgument("name", "Ada");
    const ecs::Entity count = level.spawn();
    level.add<Text>(count);
    level.add<LocalizedText>(count, LocalizedText{.key = "items", .count = 3});

    std::string first;
    std::string second;
    std::string third;
    std::string afterSwitch;
    std::string afterPlural;
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        ecs::World& world = level.world();
        if (self.frameCount() == 2) {
            first = world.get<Text>(title).text;
            second = world.get<Text>(greeting).text;
            third = world.get<Text>(count).text;
            CHECK(self.console().execute("game.language en").ok); // the console switches it
        }
        if (self.frameCount() == 4) {
            afterSwitch = world.get<Text>(title).text + "|" + world.get<Text>(greeting).text;
            world.get<LocalizedText>(count).setCount(1); // a change of the entity's own shows again
        }
        if (self.frameCount() == 5) {
            afterPlural = world.get<Text>(count).text;
        }
    }}));
    CHECK(first == "Jouer");
    CHECK(second == "Bonjour, Ada !");
    CHECK(third == "3 objets");
    CHECK(afterSwitch == "Play|Hello, Ada!");
    CHECK(afterPlural == "1 item");
}

TEST_CASE("App: the language falls back, and localizer() changes show in the console variable",
          "[engine][app][localization]") {
    const test::LogCapture logs;
    Game game; // no language given: the fallback, English
    CHECK(game.app->localizer().language() == "en");
    CHECK(game.app->console().execute("game.language").output == "game.language = en");
    game.app->localizer().setLanguage("fr");
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            CHECK(self.console().execute("game.language").output == "game.language = fr");
        }
    }}));
}

TEST_CASE("App: an edited language file shows in its texts while the game runs, a broken one keeps the old",
          "[engine][app][localization][hot_reload]") {
    const test::LogCapture logs; // the missing file and the broken edit are warnings
    AppConfig config;
    config.hotReload = {.enabled = true};
    config.maxFrames = 40;
    Game game{config};
    Scene& level = game.app->scenes().create("level");
    game.app->scenes().switchTo(level);
    const ecs::Entity title = level.spawn();
    level.add<Text>(title);
    level.add<LocalizedText>(title, LocalizedText{.key = "menu.play"});

    std::string before;
    std::string edited;
    std::string broken;
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        const std::string& shown = level.world().get<Text>(title).text;
        if (self.frameCount() == 2) {
            before = shown;
            game.files->addTextFile("/game/assets/lang/en.tlang",
                                    R"({"version": 1, "language": "en", "strings": {"menu.play": "Start"}})");
        }
        if (self.frameCount() == 20) {
            edited = shown;
            game.files->addTextFile("/game/assets/lang/en.tlang", "{ this is not a table ");
        }
        if (self.frameCount() == 38) {
            broken = shown;
        }
    }}));
    CHECK(before == "Play");
    CHECK(edited == "Start");
    CHECK(broken == "Start"); // the broken file was refused: the last good table stays
}
