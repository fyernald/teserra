// Localization (#594, docs/architecture/ecs.md#localization): the text of the game in three languages, from
// JSON tables (assets/lang/en.tlang, fr.tlang and de.tlang), shown by Text entities that follow the language
// while the game runs. A plural form follows the count, a name fills a placeholder, and German lacks one
// line, which shows in English with one line in the log.
//
//   1, 2, 3     English, French, German (the console variable game.language does the same)
//   Up, Down    more or fewer apples, to see the plural forms
//   Esc         quit
//
//   teserra_localization                                   until Escape or close
//   teserra_localization --autoplay --frames 150           smoke run: goes through the languages by itself
//   teserra_localization --set game.language=fr            starts in French

#include <teserra/scene/localized_text.hpp>
#include <teserra/teserra.hpp>

#include <algorithm>
#include <array>
#include <string_view>

using namespace teserra::prelude;
using teserra::scene::LocalizedText;

namespace {

Entity addLine(Scene& level, Vec3 position, f32 size, Color color, LocalizedText text) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = position});
    level.add<Text>(entity, Text{.text = {}, .size = size, .color = color, .wrapWidth = 17.0F});
    level.add<LocalizedText>(entity, std::move(text));
    return entity;
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: localization",
             .windowSize = {1280, 720},
             .languageFiles = {"assets://lang/en.tlang", "assets://lang/fr.tlang", "assets://lang/de.tlang"},
             .language = "en",
             .fallbackLanguage = "en",
             .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }

    Scene& level = app.scenes().create("localization");
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F},
                                     .clearColor = {.r = 0.07F, .g = 0.08F, .b = 0.11F, .a = 1.0F}});
    const Color gold{.r = 1.0F, .g = 0.75F, .b = 0.2F, .a = 1.0F};
    const Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    const Color gray{.r = 0.6F, .g = 0.65F, .b = 0.75F, .a = 1.0F};
    addLine(level, {-8.5F, 4.0F, 0.0F}, 1.2F, gold, {.key = "title"});
    LocalizedText greeting{.key = "greeting"};
    greeting.setArgument("name", "Ada");
    addLine(level, {-8.5F, 1.8F, 0.0F}, 0.6F, white, std::move(greeting));
    const Entity apples = addLine(level, {-8.5F, 0.2F, 0.0F}, 0.6F, white, {.key = "apples", .count = 3});
    addLine(level, {-8.5F, -1.6F, 0.0F}, 0.4F, gray, {.key = "tip"});
    addLine(level, {-8.5F, -4.4F, 0.0F}, 0.35F, gray, {.key = "hint"});

    constexpr std::array<std::string_view, 3> kLanguages{"en", "fr", "de"};
    i64 count = 3;
    u32 frame = 0;
    const int exitCode = app.run(level, {.update = [&](App& running, f32) {
                                     ++frame;
                                     const Input& input = running.input();
                                     if (input.wasPressed(Key::Escape)) {
                                         running.quit();
                                     }
                                     for (usize index = 0; index < kLanguages.size(); ++index) {
                                         if (input.wasPressed(static_cast<Key>(static_cast<int>(Key::Digit1) +
                                                                               static_cast<int>(index)))) {
                                             running.localizer().setLanguage(kLanguages[index]);
                                         }
                                     }
                                     if (autoplay && frame % 40 == 0) {
                                         running.localizer().setLanguage(kLanguages[(frame / 40) % 3]);
                                         count = static_cast<i64>(frame / 40);
                                         level.world().get<LocalizedText>(apples).setCount(count);
                                     }
                                     const bool up = input.wasPressed(Key::Up);
                                     if (up || input.wasPressed(Key::Down)) {
                                         count = std::max<i64>(count + (up ? 1 : -1), 0);
                                         level.world().get<LocalizedText>(apples).setCount(count);
                                     }
                                 }});
    log::flush();
    return exitCode;
}
