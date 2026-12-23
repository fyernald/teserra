// Localization (#688): language tables by key with placeholders and plural forms, a fallback, and the check
// that lists what a language lacks.

#include <teserra/scene/localization.hpp>

#include <teserra/test/log_capture.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr std::string_view kEnglish = R"({"version": 1, "language": "en", "strings": {
  "menu.play": "Play",
  "menu.quit": "Quit",
  "greeting": "Hello, {name}!",
  "items": {"one": "{count} item", "other": "{count} items"},
  "only.english": "Only here"}})";

constexpr std::string_view kFrench = R"({"version": 1, "language": "fr", "strings": {
  "menu.play": "Jouer",
  "greeting": "Bonjour, {name} !",
  "items": {"one": "{count} objet", "other": "{count} objets"}}})";

constexpr std::string_view kRussian = R"({"version": 1, "language": "ru", "strings": {
  "items": {"one": "{count} предмет", "few": "{count} предмета", "many": "{count} предметов", "other": "{count} предмета"}}})";

Localizer game() {
    Localizer text;
    REQUIRE(text.addLanguage(kEnglish).has_value());
    REQUIRE(text.addLanguage(kFrench).has_value());
    REQUIRE(text.addLanguage(kRussian).has_value());
    text.setFallback("en");
    return text;
}

} // namespace

TEST_CASE("pluralCategory: the form a count takes in each language", "[scene][localization]") {
    const auto name = [](std::string_view language, i64 count) {
        return std::string(pluralCategoryName(pluralCategory(language, count)));
    };
    // English: one and other.
    CHECK(name("en", 1) == "one");
    CHECK(name("en", 0) == "other");
    CHECK(name("en", 2) == "other");
    CHECK(name("en", 21) == "other");
    // French and Portuguese call 0 and 1 one.
    CHECK(name("fr", 0) == "one");
    CHECK(name("fr", 1) == "one");
    CHECK(name("fr", 2) == "other");
    CHECK(name("pt-BR", 1) == "one");
    // Russian: one, few and many.
    CHECK(name("ru", 1) == "one");
    CHECK(name("ru", 2) == "few");
    CHECK(name("ru", 5) == "many");
    CHECK(name("ru", 11) == "many");
    CHECK(name("ru", 21) == "one");
    CHECK(name("ru", 22) == "few");
    CHECK(name("ru", 112) == "many");
    // Polish.
    CHECK(name("pl", 1) == "one");
    CHECK(name("pl", 3) == "few");
    CHECK(name("pl", 5) == "many");
    CHECK(name("pl", 21) == "many");
    CHECK(name("pl", 22) == "few");
    // Czech.
    CHECK(name("cs", 1) == "one");
    CHECK(name("cs", 4) == "few");
    CHECK(name("cs", 5) == "other");
    // Arabic has all six.
    CHECK(name("ar", 0) == "zero");
    CHECK(name("ar", 1) == "one");
    CHECK(name("ar", 2) == "two");
    CHECK(name("ar", 3) == "few");
    CHECK(name("ar", 11) == "many");
    CHECK(name("ar", 100) == "other");
    // No plural forms.
    CHECK(name("ja", 1) == "other");
    CHECK(name("zh_CN", 5) == "other");
    // An unknown language follows English, the code is read in any case, and the sign does not matter.
    CHECK(name("xx", 1) == "one");
    CHECK(name("EN", 1) == "one");
    CHECK(name("en", -1) == "one");
    CHECK(name("ru", -2) == "few");
}

TEST_CASE("Localizer: a key in the language in use, with its placeholders", "[scene][localization]") {
    Localizer text = game();
    text.setLanguage("en");
    CHECK(text.translate("menu.play") == "Play");
    Variables name;
    name.set("name", "Ada");
    CHECK(text.translate("greeting", name) == "Hello, Ada!");
    text.setLanguage("fr");
    CHECK(text.translate("menu.play") == "Jouer");
    CHECK(text.translate("greeting", name) == "Bonjour, Ada !");
    CHECK(text.has("menu.play"));
    CHECK_FALSE(text.has("menu.quit"));
}

TEST_CASE("Localizer: plural forms by count in English, French and Russian", "[scene][localization]") {
    Localizer text = game();
    text.setLanguage("en");
    CHECK(text.translate("items", 1) == "1 item");
    CHECK(text.translate("items", 2) == "2 items");
    CHECK(text.translate("items", 21) == "21 items");
    text.setLanguage("fr");
    CHECK(text.translate("items", 0) == "0 objet");
    CHECK(text.translate("items", 1) == "1 objet");
    CHECK(text.translate("items", 5) == "5 objets");
    text.setLanguage("ru");
    CHECK(text.translate("items", 1) == "1 предмет");
    CHECK(text.translate("items", 2) == "2 предмета");
    CHECK(text.translate("items", 5) == "5 предметов");
    CHECK(text.translate("items", 21) == "21 предмет");
    // Without a count a plural entry shows its "other", and text that is not plural ignores the count.
    CHECK(text.translate("items") == "{count} предмета");
    text.setLanguage("en");
    CHECK(text.translate("menu.play", 5) == "Play");
}

TEST_CASE("Localizer: a missing key falls back, then shows itself, and is reported once",
          "[scene][localization]") {
    const test::LogCapture logs;
    Localizer text = game();
    text.setLanguage("fr");
    CHECK(text.translate("menu.quit") == "Quit"); // the fallback's text
    CHECK(text.translate("menu.quit") == "Quit");
    CHECK(text.translate("nowhere") == "nowhere"); // the key itself
    usize reports = 0;
    for (const test::CapturedLog& record : logs.records()) {
        reports += record.message.find("'menu.quit'") != std::string::npos ? 1U : 0U;
    }
    CHECK(reports == 1);    // once, not at every call
    text.setLanguage("xx"); // a language with no table: everything falls back
    CHECK(text.translate("menu.play") == "Play");
}

TEST_CASE("Localizer: missingKeys lists what a language lacks, so a test can fail on it",
          "[scene][localization]") {
    Localizer text = game();
    CHECK(text.missingKeys("fr", "en") == std::vector<std::string>{"menu.quit", "only.english"});
    CHECK(text.missingKeys("en", "en").empty());
    CHECK(text.missingKeys("xx", "en").size() == 5); // no table lacks everything
    CHECK(text.missingKeys("en", "xx").empty());     // nothing to compare with
}

TEST_CASE("Localizer: the revision changes with the language, the fallback and the tables",
          "[scene][localization]") {
    Localizer text;
    const u32 start = text.revision();
    REQUIRE(text.addLanguage(kEnglish).has_value());
    CHECK(text.revision() != start);
    const u32 afterTable = text.revision();
    text.setLanguage("en");
    CHECK(text.revision() != afterTable);
    const u32 afterLanguage = text.revision();
    text.setLanguage("en"); // no change
    CHECK(text.revision() == afterLanguage);
    text.setFallback("en");
    CHECK(text.revision() != afterLanguage);
    CHECK(text.languages() == std::vector<std::string>{"en"});
    CHECK(text.hasLanguage("en"));
    CHECK_FALSE(text.hasLanguage("fr"));
}

TEST_CASE("Localizer: a table can be replaced, and bad tables are refused with the key named",
          "[scene][localization]") {
    Localizer text;
    REQUIRE(text.addLanguage(kEnglish).has_value());
    REQUIRE(text.addLanguage(R"({"version": 1, "language": "en", "strings": {"menu.play": "Start"}})")
                .has_value());
    text.setLanguage("en");
    CHECK(text.translate("menu.play") == "Start");
    CHECK(text.languages().size() == 1);

    const auto message = [&](std::string_view json) {
        const Result<void> result = text.addLanguage(json);
        return result ? std::string{} : result.error().message;
    };
    CHECK_FALSE(message("{not json").empty());
    CHECK_FALSE(message(R"({"version": 2, "language": "en", "strings": {}})").empty());
    CHECK_FALSE(message(R"({"version": 1, "strings": {}})").empty());
    CHECK(message(R"({"version": 1, "language": "de", "strings": {"a": 3}})").find("'a'") !=
          std::string::npos);
    CHECK(message(R"({"version": 1, "language": "de", "strings": {"a": {"one": "x"}}})").find("other") !=
          std::string::npos);
    CHECK(message(R"({"version": 1, "language": "de", "strings": {"a": {"lots": "x", "other": "y"}}})")
              .find("lots") != std::string::npos);
    CHECK_FALSE(text.hasLanguage("de")); // nothing was added by a refused file
}

// ---- formatting by language (#703) ------------------------------------------------------------------------

TEST_CASE("formatInteger and formatNumber: the grouping and decimal separators of the language",
          "[scene][localization][format]") {
    CHECK(formatInteger("en", 1234567) == "1,234,567");
    CHECK(formatInteger("de", 1234567) == "1.234.567");
    CHECK(formatInteger("fr", 1234567) == "1\xE2\x80\xAF"
                                          "234\xE2\x80\xAF"
                                          "567"); // narrow no-break spaces
    CHECK(formatInteger("ru", 1234567) == "1\xC2\xA0"
                                          "234\xC2\xA0"
                                          "567"); // no-break spaces
    CHECK(formatInteger("ja", 1234567) == "1,234,567");
    CHECK(formatInteger("en", 999) == "999");
    CHECK(formatInteger("en", 1000) == "1,000");
    CHECK(formatInteger("en", -1234) == "-1,234");
    CHECK(formatInteger("en", 0) == "0");
    CHECK(formatInteger("en", std::numeric_limits<i64>::min()) == "-9,223,372,036,854,775,808");
    CHECK(formatNumber("en", 1234567.5, 1) == "1,234,567.5");
    CHECK(formatNumber("de", 1234567.5, 2) == "1.234.567,50");
    CHECK(formatNumber("fr", 1234.5, 2) == "1\xE2\x80\xAF"
                                           "234,50");
    CHECK(formatNumber("ja", 1234567.5, 0) == "1,234,568"); // rounded to the places
    CHECK(formatNumber("en", -0.4, 0) == "0");              // a negative that rounds to zero has no sign
    CHECK(formatNumber("en", -1234.56, 1) == "-1,234.6");
    CHECK(formatNumber("en", 12.0, 0) == "12");
    CHECK(formatNumber("xx", 1234.5, 1) == "1,234.5"); // an unknown language follows English
    CHECK(formatNumber("en", std::nan(""), 2) == "NaN");
    CHECK(formatNumber("en", std::numeric_limits<f64>::infinity(), 2) == "inf");
    CHECK(formatNumber("en", 1.5, 99) == "1.500000000000000"); // the places are capped at 15
}

TEST_CASE("formatList: a list as a sentence of the language", "[scene][localization][format]") {
    const std::vector<std::string> none;
    const std::vector<std::string> one{"red"};
    const std::vector<std::string> two{"red", "green"};
    const std::vector<std::string> three{"red", "green", "blue"};
    CHECK(formatList("en", none).empty());
    CHECK(formatList("en", one) == "red");
    CHECK(formatList("en", two) == "red and green");
    CHECK(formatList("en", three) == "red, green, and blue"); // the serial comma
    CHECK(formatList("de", three) == "red, green und blue");
    CHECK(formatList("fr", three) == "red, green et blue");
    CHECK(formatList("es", two) == "red y green");
    CHECK(formatList("ru", three) == "red, green \xD0\xB8 blue");
    CHECK(formatList("ja", three) == "red\xE3\x80\x81green\xE3\x80\x81"
                                     "blue");
    CHECK(formatList("zh", three) == "red\xE3\x80\x81green\xE5\x92\x8C"
                                     "blue");
    CHECK(formatList("xx", three) == "red, green, and blue");
}

TEST_CASE("formatDate and formatTime: the order, separators and clock of the language",
          "[scene][localization][format]") {
    CHECK(formatDate("en", 2026, 12, 4) == "12/4/2026");
    CHECK(formatDate("de", 2026, 12, 4) == "04.12.2026");
    CHECK(formatDate("fr", 2026, 12, 4) == "04/12/2026");
    CHECK(formatDate("ja", 2026, 12, 4) == "2026/12/4");
    CHECK(formatDate("sv", 2026, 12, 4) == "2026-12-04");
    CHECK(formatDate("nl", 2026, 12, 4) == "4-12-2026");
    CHECK(formatDate("ko", 2026, 12, 4) == "2026. 12. 4.");
    CHECK(formatTime("en", 15, 5) == "3:05 PM");
    CHECK(formatTime("en", 0, 30) == "12:30 AM");
    CHECK(formatTime("en", 12, 0) == "12:00 PM");
    CHECK(formatTime("de", 15, 5) == "15:05");
    CHECK(formatTime("ja", 7, 9) == "07:09");
    CHECK(formatTime("en", 25, 61) == "1:01 AM"); // out of range wraps, never garbage
}

TEST_CASE("Localizer: the formatting follows the language in use", "[scene][localization][format]") {
    Localizer text;
    text.setLanguage("de");
    CHECK(text.formatInteger(1234567) == "1.234.567");
    CHECK(text.formatNumber(2.5, 2) == "2,50");
    CHECK(text.formatDate(2026, 12, 14) == "14.12.2026");
    CHECK(text.formatTime(9, 30) == "09:30");
    const std::vector<std::string> items{"a", "b", "c"};
    CHECK(text.formatList(items) == "a, b und c");
    text.setLanguage("en");
    CHECK(text.formatNumber(2.5, 2) == "2.50");
}

TEST_CASE("Localizer: keys and texts give a table as it is", "[scene][localization]") {
    Localizer text;
    REQUIRE(text.addLanguage(R"({"version": 1, "language": "en", "strings": {"b": "Hi {name}",
        "a": {"other": "{count} items", "one": "an item"}}})"));
    CHECK(text.keys("en") == std::vector<std::string>{"a", "b"});
    CHECK(text.keys("fr").empty());
    CHECK(text.texts("en", "b") == std::vector<std::string_view>{"Hi {name}"});
    CHECK(text.texts("en", "a") == std::vector<std::string_view>{"an item", "{count} items"});
    CHECK(text.texts("en", "c").empty());
    CHECK(text.texts("fr", "a").empty());
}
