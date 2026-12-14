// LocalizedText (#689): the Text of an entity shows the translation of its key, and shows it again when the
// language, the tables or its own arguments change.

#include <teserra/scene/localized_text.hpp>

#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr std::string_view kEnglish = R"({"version": 1, "language": "en", "strings": {
  "hello": "Hello, {name}!", "items": {"one": "{count} item", "other": "{count} items"}}})";
constexpr std::string_view kFrench = R"({"version": 1, "language": "fr", "strings": {
  "hello": "Bonjour, {name} !", "items": {"one": "{count} objet", "other": "{count} objets"}}})";

} // namespace

TEST_CASE("LocalizedText: without a localizer the text is left as it is", "[scene][localization]") {
    Scene level{"text"};
    const ecs::Entity label = level.spawn();
    level.add<Text>(label, Text{.text = "placeholder"});
    level.add<LocalizedText>(label, LocalizedText{.key = "hello"});
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(label).text == "placeholder");
}

TEST_CASE("LocalizedText: the key, the count and the arguments show, and again when the language changes",
          "[scene][localization]") {
    Localizer localizer;
    REQUIRE(localizer.addLanguage(kEnglish).has_value());
    REQUIRE(localizer.addLanguage(kFrench).has_value());
    localizer.setFallback("en");
    localizer.setLanguage("en");

    Scene level{"text"};
    level.world().resource<LocalizationContext>().localizer = &localizer;
    const ecs::Entity greeting = level.spawn();
    level.add<Text>(greeting);
    level.add<LocalizedText>(greeting, LocalizedText{.key = "hello"});
    level.world().get<LocalizedText>(greeting).setArgument("name", "Ada");
    const ecs::Entity count = level.spawn();
    level.add<Text>(count);
    level.add<LocalizedText>(count, LocalizedText{.key = "items", .count = 2});
    const ecs::Entity plain = level.spawn(); // a LocalizedText without a Text: nothing to show it on
    level.add<LocalizedText>(plain, LocalizedText{.key = "hello"});

    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(greeting).text == "Hello, Ada!");
    CHECK(level.world().get<Text>(count).text == "2 items");

    localizer.setLanguage("fr");
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(greeting).text == "Bonjour, Ada !");
    CHECK(level.world().get<Text>(count).text == "2 objets");

    level.world().get<LocalizedText>(count).setCount(1);
    level.world().get<LocalizedText>(greeting).setArgument("name", "Bob");
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(count).text == "1 objet");
    CHECK(level.world().get<Text>(greeting).text == "Bonjour, Bob !");

    // A text that was set by hand is not touched until something changes.
    level.world().get<Text>(count).text = "by hand";
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(count).text == "by hand");
    level.world().get<LocalizedText>(count).setKey("items");
    level.run(ecs::Phase::PostUpdate);
    CHECK(level.world().get<Text>(count).text == "1 objet");
}
