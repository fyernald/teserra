// A text field in an App (#714): the keyboard of the frame reaches the focused UiTextInput through the App's
// feed, a held key repeats, and copy, cut and paste go through the window's clipboard.

#include <teserra/engine/app.hpp>
#include <teserra/platform/services.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::engine;
using namespace teserra::scene;

namespace {

platform::KeyChanged key(platform::Key which, bool down) {
    return {.key = which, .down = down, .repeat = false};
}

void typeText(test::HeadlessPlatform& platform, u64 poll, std::u32string_view text) {
    for (const char32_t c : text) {
        platform.queueEvent(poll, platform::TextEntered{.codepoint = c});
    }
}

// A chord: modifier and key down on one poll, up on the next.
void chord(test::HeadlessPlatform& platform, u64 poll, platform::Key modifier, platform::Key which) {
    platform.queueEvent(poll, key(modifier, true));
    platform.queueEvent(poll, key(which, true));
    platform.queueEvent(poll + 1, key(which, false));
    platform.queueEvent(poll + 1, key(modifier, false));
}

struct Game {
    // `handheldUiScale` is AppConfig's: 1 keeps one pixel per UI unit on a Steam Deck too.
    explicit Game(f32 handheldUiScale = 1.0F) {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        platform->setFrameTimes({std::chrono::milliseconds{50}});
        headless = platform.get();
        app = std::make_unique<App>(AppConfig{.title = "Text input test",
                                              .backend = rhi::Backend::Null,
                                              .maxFrames = 40,
                                              .services = {.handheldUiScale = handheldUiScale},
                                              .crashReports = false},
                                    std::move(platform));
        REQUIRE(app->isInitialized());
        level = &app->scenes().create("form");
        app->scenes().switchTo(*level);
        field = level->spawn();
        level->add<UiRect>(field, UiRect::anchored({0.0F, 0.0F}, {100.0F, 100.0F}, {200.0F, 30.0F}));
        level->add<UiButton>(field);
        level->add<UiTextInput>(field);
        level->add<Text>(field);
    }

    UiTextInput& input() { return level->world().get<UiTextInput>(field); }

    test::HeadlessPlatform* headless = nullptr;
    std::unique_ptr<App> app;
    Scene* level = nullptr;
    ecs::Entity field;
};

} // namespace

TEST_CASE("App: typed text, backspace and a held key repeating reach the focused text field",
          "[engine][app][ui]") {
    Game game;
    typeText(*game.headless, 3, U"helloé");                            // the last is an e acute
    game.headless->queueEvent(5, key(platform::Key::Backspace, true)); // held from poll 5 to poll 25
    game.headless->queueEvent(25, key(platform::Key::Backspace, false));
    std::string typed;
    std::string afterOnePress;
    std::string afterRepeats;
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            game.level->world().resource<UiFocus>().focused = game.field; // the field has the focus
        }
        if (self.frameCount() == 3) {
            typed = game.input().text; // the frame of the typing, before the key goes down
        }
        if (self.frameCount() == 7) {
            afterOnePress = game.input().text; // 0.15 s after the press: no repeat yet
        }
        if (self.frameCount() == 30) {
            afterRepeats = game.input().text;
        }
    }}));
    CHECK(typed == "hello\xC3\xA9"); // e acute, as two UTF-8 bytes
    CHECK(afterOnePress == "hello"); // the first press took the e acute, whole
    CHECK(afterRepeats.empty());     // held past 0.4 s the key repeats on, and takes the rest
}

TEST_CASE("App: select all, cut and paste go through the window's clipboard", "[engine][app][ui]") {
    Game game;
    typeText(*game.headless, 3, U"copy me");
    chord(*game.headless, 5, platform::Key::LeftControl, platform::Key::A);
    chord(*game.headless, 8, platform::Key::LeftControl, platform::Key::X);
    chord(*game.headless, 12, platform::Key::LeftControl, platform::Key::V);
    chord(*game.headless, 15, platform::Key::LeftControl, platform::Key::V);
    std::string afterCut;
    std::string clipboardAfterCut;
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            game.level->world().resource<UiFocus>().focused = game.field;
        }
        if (self.frameCount() == 10) {
            afterCut = game.input().text;
            clipboardAfterCut = game.headless->clipboard();
        }
    }}));
    CHECK(afterCut.empty());                      // cut took the text out
    CHECK(clipboardAfterCut == "copy me");        // and put it on the clipboard
    CHECK(game.input().text == "copy mecopy me"); // two pastes
}

TEST_CASE("App: a text field that takes the focus on a Steam Deck asks once for the on-screen keyboard",
          "[engine][app][ui]") {
    Game game;
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& deck = *owned;
    deck.setDeviceKind(platform::DeviceKind::SteamDeck);
    deck.setShowsTextInput(true);
    game.app->services().add(std::move(owned));
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            game.level->world().resource<UiFocus>().focused = game.field;
        }
    }}));
    const auto asked = std::ranges::count_if(
        deck.calls(), [](const std::string& call) { return call.starts_with("showTextInput "); });
    CHECK(asked == 1);
    const auto call = std::ranges::find_if(
        deck.calls(), [](const std::string& entry) { return entry.starts_with("showTextInput "); });
    REQUIRE(call != deck.calls().end());
    CHECK(call->ends_with(" 200 30")); // the field's size: one pixel per UI unit at 720 lines
}

TEST_CASE("App: a text field on a desktop with a keyboard asks for no on-screen keyboard",
          "[engine][app][ui]") {
    Game game;
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& desktop = *owned;
    desktop.setShowsTextInput(true);
    game.app->services().add(std::move(owned));
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            game.level->world().resource<UiFocus>().focused = game.field;
        }
    }}));
    CHECK(std::ranges::none_of(desktop.calls(),
                               [](const std::string& call) { return call.starts_with("showTextInput"); }));
}

TEST_CASE("App: on a Steam Deck every scene's UI is larger by the handheld scale", "[engine][app][ui]") {
    Game game(1.5F);
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& deck = *owned;
    game.app->services().add(std::move(owned));
    f32 onDesktop = 0.0F;
    f32 onDeck = 0.0F;
    static_cast<void>(game.app->run({.update = [&](App& self, f32) {
        const UiSettings& ui = game.level->world().resource<UiSettings>();
        if (self.frameCount() == 2) {
            onDesktop = ui.deviceScale;
            deck.setDeviceKind(platform::DeviceKind::SteamDeck);
        }
        if (self.frameCount() == 4) {
            onDeck = ui.deviceScale;
        }
    }}));
    CHECK(onDesktop == 1.0F);
    CHECK(onDeck == 1.5F);
}
