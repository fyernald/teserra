// Presence files (#609): templates read from a .tpresence file and filled from the game's values, the party
// and the elapsed time, and files that are not one.

#include <teserra/assets/presence_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("Presence files: the fields are filled from the values", "[assets][presence]") {
    const Result<PresenceFile> file = PresenceFile::parse(R"({
        "version": 1,
        "state": "Level {level}",
        "details": "{goblins} goblins left",
        "largeImage": "forest", "largeImageText": "{zone}",
        "smallImage": "{class}", "smallImageText": "Playing as {class}",
        "party": "{players}", "partyMax": "4",
        "elapsed": true,
        "editorNote": "ignored"
    })");
    REQUIRE(file.has_value());
    CHECK(file->state() == "Level {level}");
    CHECK(file->elapsed());
    platform::PresenceValues values;
    values.set("level", 3);
    values.set("goblins", 12);
    values.set("zone", "the Mines");
    values.set("class", "archer");
    values.set("players", 2);

    const platform::Presence presence = file->fill(values, 1'800'000'000);

    CHECK(presence.state == "Level 3");
    CHECK(presence.details == "12 goblins left");
    CHECK(presence.largeImage == "forest");
    CHECK(presence.largeImageText == "the Mines");
    CHECK(presence.smallImage == "archer");
    CHECK(presence.smallImageText == "Playing as archer");
    CHECK(presence.partySize == 2);
    CHECK(presence.partyMax == 4);
    CHECK(presence.startSeconds == 1'800'000'000);
    CHECK_FALSE(presence.endSeconds.has_value());
}

TEST_CASE("Presence files: no party without two whole numbers, and no time without elapsed",
          "[assets][presence]") {
    const Result<PresenceFile> file = PresenceFile::parse(
        R"({"version": 1, "state": "In the menu", "party": "{players}", "partyMax": "4"})");
    REQUIRE(file.has_value());
    platform::PresenceValues values;

    platform::Presence presence = file->fill(values, 1'800'000'000);
    CHECK(presence.state == "In the menu");
    CHECK(presence.partySize == 0); // "players" is not set
    CHECK(presence.partyMax == 0);
    CHECK_FALSE(presence.startSeconds.has_value());

    values.set("players", "two");
    CHECK(file->fill(values).partySize == 0);
    values.set("players", 6);
    presence = file->fill(values);
    CHECK(presence.partySize == 6);
    CHECK(presence.partyMax == 6); // never smaller than the party
}

TEST_CASE("Presence files: what is not a presence file is refused with the reason", "[assets][presence]") {
    CHECK_THAT(PresenceFile::parse("not json").error().message, ContainsSubstring("is JSON"));
    CHECK_THAT(PresenceFile::parse(R"({"version": 2})").error().message, ContainsSubstring("\"version\" 1"));
    CHECK_THAT(PresenceFile::parse(R"({"version": 1, "state": 3})").error().message,
               ContainsSubstring("\"state\" is a string"));
    CHECK_THAT(PresenceFile::parse(R"({"version": 1, "elapsed": "yes"})").error().message,
               ContainsSubstring("\"elapsed\" is true or false"));
    CHECK(PresenceFile::parse(R"({"version": 1})").has_value());
}
