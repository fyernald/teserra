// SaveData: a missing file, a corrupt one kept as .bad, a version, and saving through the mount table.

#include <teserra/assets/save_data.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

// A file system with the user's directory mounted as user://.
struct SaveFixture {
    SaveFixture() {
        files.addDirectory("/user/lantern");
        REQUIRE(mounts.mount("user", "/user/lantern"));
    }

    // The text of the file at `path`, or "<missing>".
    std::string text(const std::string& path) {
        const Result<std::vector<std::byte>> bytes = files.readFile(path);
        if (!bytes) {
            return "<missing>";
        }
        std::string result;
        for (const std::byte byte : *bytes) {
            result += static_cast<char>(byte);
        }
        return result;
    }

    test::MemoryFileSystem files;
    MountTable mounts{files};
    SaveData save{mounts, "user://progress.json"};
};

// The root of the loaded document, or a missing value.
JsonValue rootOf(const SaveLoad& loaded) {
    return loaded.document ? loaded.document->root() : JsonValue{};
}

} // namespace

TEST_CASE("SaveData: a missing file loads as the defaults", "[assets][save_data]") {
    SaveFixture fixture;

    const SaveLoad loaded = fixture.save.load();

    CHECK(loaded.status == SaveStatus::Missing);
    CHECK_FALSE(loaded.document.has_value());
    CHECK_FALSE(fixture.files.exists("/user/lantern/progress.json.bad"));
}

TEST_CASE("SaveData: saves a version and the members, and loads them back", "[assets][save_data]") {
    SaveFixture fixture;

    const Result<void> saved = fixture.save.save(3, [](JsonWriter& json) {
        json.key("embers").integer(120);
        json.key("volume").number(0.5);
        json.key("unlocked").beginArray().string("bolts").endArray();
    });
    REQUIRE(saved.has_value());
    CHECK(fixture.text("/user/lantern/progress.json") ==
          R"({"version": 3, "embers": 120, "volume": 0.5, "unlocked": ["bolts"]})");

    const SaveLoad loaded = fixture.save.load();
    REQUIRE(loaded.status == SaveStatus::Loaded);
    REQUIRE(loaded.document.has_value());
    CHECK(loaded.version == 3);
    CHECK(rootOf(loaded)["embers"].asInt() == 120);
    CHECK(rootOf(loaded)["volume"].asNumber() == 0.5);
    CHECK(rootOf(loaded)["unlocked"].size() == 1);
}

TEST_CASE("SaveData: saving replaces the previous file", "[assets][save_data]") {
    SaveFixture fixture;
    REQUIRE(fixture.save.save(1, [](JsonWriter& json) { json.key("embers").integer(1); }).has_value());
    REQUIRE(fixture.save.save(2, [](JsonWriter& json) { json.key("embers").integer(2); }).has_value());

    const SaveLoad loaded = fixture.save.load();
    REQUIRE(loaded.status == SaveStatus::Loaded);
    CHECK(loaded.version == 2);
    CHECK(rootOf(loaded)["embers"].asInt() == 2);
}

TEST_CASE("SaveData: a save with no members is just the version", "[assets][save_data]") {
    SaveFixture fixture;

    REQUIRE(fixture.save.save(1, nullptr).has_value());

    CHECK(fixture.text("/user/lantern/progress.json") == R"({"version": 1})");
}

TEST_CASE("SaveData: a file that is not JSON loads as the defaults and is kept as .bad",
          "[assets][save_data]") {
    SaveFixture fixture;
    test::LogCapture log;
    fixture.files.addTextFile("/user/lantern/progress.json", "{\"version\": 1, \"embers\": 12");

    const SaveLoad loaded = fixture.save.load();

    CHECK(loaded.status == SaveStatus::Corrupt);
    CHECK_FALSE(loaded.document.has_value());
    CHECK(fixture.text("/user/lantern/progress.json.bad") == "{\"version\": 1, \"embers\": 12");
    // The file itself stays until the next save replaces it.
    CHECK(fixture.text("/user/lantern/progress.json") == "{\"version\": 1, \"embers\": 12");
    REQUIRE(log.records().size() == 1);
    CHECK(log.records().front().level == LogLevel::Warn);
    CHECK_THAT(log.records().front().message, ContainsSubstring("progress.json"));
    CHECK_THAT(log.records().front().message, ContainsSubstring("progress.json.bad"));
}

TEST_CASE("SaveData: a file without an integer version is corrupt", "[assets][save_data]") {
    SaveFixture fixture;
    test::LogCapture log;

    SECTION("no version") {
        fixture.files.addTextFile("/user/lantern/progress.json", R"({"embers": 3})");
    }
    SECTION("a version that is not an integer") {
        fixture.files.addTextFile("/user/lantern/progress.json", R"({"version": "one"})");
    }
    SECTION("a top-level array") {
        fixture.files.addTextFile("/user/lantern/progress.json", "[1, 2]");
    }
    SECTION("an empty file") {
        fixture.files.addTextFile("/user/lantern/progress.json", "");
    }

    CHECK(fixture.save.load().status == SaveStatus::Corrupt);
    CHECK(fixture.files.exists("/user/lantern/progress.json.bad"));
}

TEST_CASE("SaveData: a newer bad file replaces the older one, and a good save recovers",
          "[assets][save_data]") {
    SaveFixture fixture;
    test::LogCapture log;
    fixture.files.addTextFile("/user/lantern/progress.json", "first");
    CHECK(fixture.save.load().status == SaveStatus::Corrupt);
    fixture.files.addTextFile("/user/lantern/progress.json", "second");
    CHECK(fixture.save.load().status == SaveStatus::Corrupt);
    CHECK(fixture.text("/user/lantern/progress.json.bad") == "second");

    REQUIRE(fixture.save.save(1, [](JsonWriter& json) { json.key("embers").integer(5); }).has_value());

    CHECK(fixture.save.load().status == SaveStatus::Loaded);
    CHECK(fixture.text("/user/lantern/progress.json.bad") == "second");
}

TEST_CASE("SaveData: without a user mount nothing loads and saving fails", "[assets][save_data]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    const SaveData save{mounts, "user://progress.json"};

    CHECK(save.load().status == SaveStatus::Missing);
    const Result<void> saved = save.save(1, nullptr);
    REQUIRE_FALSE(saved.has_value());
    CHECK(saved.error().code == ErrorCode::NotFound);
}
