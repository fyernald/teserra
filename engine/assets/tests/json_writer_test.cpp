// The JSON writer: every value type, nesting, escaping, and that what it writes reads back.

#include <teserra/assets/json_writer.hpp>

#include <teserra/assets/json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>

using namespace teserra;
using namespace teserra::assets;

TEST_CASE("JsonWriter: writes values of every type", "[assets][json_writer]") {
    JsonWriter json;
    CHECK_FALSE(json.isComplete());
    json.beginObject();
    json.key("name").string("level");
    json.key("width").integer(64);
    json.key("negative").integer(-3);
    json.key("scale").number(1.5);
    json.key("visible").boolean(true);
    json.key("hidden").boolean(false);
    json.key("nothing").null();
    json.endObject();

    CHECK(json.isComplete());
    CHECK(json.text() == R"({"name": "level", "width": 64, "negative": -3, "scale": 1.5, )"
                         R"("visible": true, "hidden": false, "nothing": null})");
}

TEST_CASE("JsonWriter: nests arrays and objects", "[assets][json_writer]") {
    JsonWriter json;
    json.beginObject();
    json.key("unlocked").beginArray().string("bolts").string("pierce").endArray();
    json.key("empty").beginArray().endArray();
    json.key("tile").beginObject().key("id").integer(7).endObject();
    json.key("grid")
        .beginArray()
        .beginArray()
        .integer(1)
        .integer(2)
        .endArray()
        .beginArray()
        .endArray()
        .endArray();
    json.endObject();

    CHECK(json.isComplete());
    CHECK(json.text() == R"({"unlocked": ["bolts", "pierce"], "empty": [], "tile": {"id": 7}, )"
                         R"("grid": [[1, 2], []]})");
}

TEST_CASE("JsonWriter: a document can be a single value", "[assets][json_writer]") {
    JsonWriter json;
    json.integer(5);
    CHECK(json.isComplete());
    CHECK(json.text() == "5");
}

TEST_CASE("JsonWriter: escapes strings", "[assets][json_writer]") {
    JsonWriter json;
    json.string("a\"b\\c\nd\te\rf\x01g/h");

    // Not a raw string: MSVC 19.44 reads the \u0001 in one as a universal character name (C3850).
    CHECK(json.text() == "\"a\\\"b\\\\c\\nd\\te\\rf\\u0001g/h\"");
}

TEST_CASE("JsonWriter: a real number reads back as the same real number", "[assets][json_writer]") {
    for (const f64 value : {0.1, 1.0 / 3.0, -2.5, 1e21, 123456789.125, 2.0, 0.0}) {
        JsonWriter json;
        json.number(value);
        const Result<JsonDocument> document = JsonDocument::parse(std::string_view(json.text()));
        REQUIRE(document.has_value());
        CHECK(document->root().asNumber() == value);
        CHECK_FALSE(document->root().isInteger()); // a whole number keeps its ".0"
    }
}

TEST_CASE("JsonWriter: a number without a JSON spelling becomes null", "[assets][json_writer]") {
    JsonWriter json;
    json.beginArray();
    json.number(std::numeric_limits<f64>::quiet_NaN());
    json.number(std::numeric_limits<f64>::infinity());
    json.endArray();

    CHECK(json.text() == "[null, null]");
}

TEST_CASE("JsonWriter: the extreme integers read back", "[assets][json_writer]") {
    JsonWriter json;
    json.beginArray();
    json.integer(std::numeric_limits<i64>::min());
    json.integer(std::numeric_limits<i64>::max());
    json.endArray();

    const Result<JsonDocument> document = JsonDocument::parse(std::string_view(json.text()));
    REQUIRE(document.has_value());
    CHECK(document->root().size() == 2);
    bool first = true;
    document->root().forEach([&](JsonValue element) {
        CHECK(element.asInt() == (first ? std::numeric_limits<i64>::min() : std::numeric_limits<i64>::max()));
        first = false;
    });
}

TEST_CASE("JsonWriter: what it writes parses", "[assets][json_writer]") {
    JsonWriter json;
    json.beginObject();
    json.key("quote \"key\"").string("line\nbreak and \xC3\xA9"); // an e with an acute accent, as UTF-8
    json.key("list").beginArray().integer(1).number(2.5).null().endArray();
    json.endObject();

    const Result<JsonDocument> document = JsonDocument::parse(std::string_view(json.text()));
    REQUIRE(document.has_value());
    CHECK(document->root()["quote \"key\""].asString() == "line\nbreak and \xC3\xA9");
    CHECK(document->root()["list"].size() == 3);
}
