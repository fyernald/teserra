// The achievements file (ADR-0046, #608): what it reads, what it refuses with a reason, and the rules that
// unlock an achievement once its stat reaches a value.

#include <teserra/assets/achievements_file.hpp>

#include <teserra/platform/services.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr std::string_view kGame = R"({
  "version": 1,
  "stats": [
    {"id": "goblins", "name": "Goblins defeated"},
    {"id": "distance", "kind": "float"}
  ],
  "achievements": [
    {"id": "ACH_FIRST_GOBLIN", "name": "First blood", "description": "Defeat a goblin.",
     "unlock": {"stat": "goblins", "atLeast": 1}},
    {"id": "ACH_HUNDRED", "name": "Exterminator", "unlock": {"stat": "goblins", "atLeast": 100}},
    {"id": "ACH_MARATHON", "hidden": true, "unlock": {"stat": "distance", "atLeast": 42.195}},
    {"id": "ACH_WIN", "name": "The end", "comment": "unlocked by the game"}
  ]
})";

AchievementsFile parsed(std::string_view json) {
    Result<AchievementsFile> file = AchievementsFile::parse(json);
    REQUIRE(file.has_value());
    return std::move(*file);
}

void requireRefused(std::string_view json, std::string_view reason) {
    const Result<AchievementsFile> file = AchievementsFile::parse(json);
    REQUIRE_FALSE(file.has_value());
    CHECK(file.error().code == ErrorCode::InvalidData);
    CHECK_THAT(file.error().message, ContainsSubstring(std::string(reason)));
}

} // namespace

TEST_CASE("AchievementsFile: reads stats, achievements and their rules in order", "[assets][achievements]") {
    const AchievementsFile file = parsed(kGame);

    REQUIRE(file.stats().size() == 2);
    CHECK(file.stats()[0] ==
          StatDefinition{.id = "goblins", .name = "Goblins defeated", .kind = StatKind::Int});
    CHECK(file.stats()[1] == StatDefinition{.id = "distance", .name = "distance", .kind = StatKind::Float});
    REQUIRE(file.achievements().size() == 4);
    CHECK(file.achievements()[0] ==
          AchievementDefinition{.id = "ACH_FIRST_GOBLIN",
                                .name = "First blood",
                                .description = "Defeat a goblin.",
                                .unlock = UnlockRule{.stat = "goblins", .atLeast = 1.0}});
    CHECK(file.achievements()[2].hidden);
    CHECK(file.achievements()[2].name == "ACH_MARATHON");
    CHECK_FALSE(file.achievements()[3].unlock.has_value());
    CHECK(file.findAchievement("ACH_WIN") == &file.achievements()[3]);
    CHECK(file.findStat("distance") == &file.stats()[1]);
    CHECK(file.findAchievement("ACH_NONE") == nullptr);
    CHECK(file.hasRules());
}

TEST_CASE("AchievementsFile: an empty file has nothing and no rules", "[assets][achievements]") {
    const AchievementsFile file = parsed(R"({"version": 1})");
    CHECK(file.stats().empty());
    CHECK(file.achievements().empty());
    CHECK_FALSE(file.hasRules());
}

TEST_CASE("AchievementsFile: refuses what it cannot use, saying why", "[assets][achievements]") {
    requireRefused("[1, 2", "is JSON");
    requireRefused(R"({"version": 2})", "\"version\" 1");
    requireRefused(R"({"version": 1, "stats": [{"name": "no id"}]})", "stat has no \"id\"");
    requireRefused(R"({"version": 1, "stats": [{"id": "a"}, {"id": "a"}]})", "'a' is listed twice");
    requireRefused(R"({"version": 1, "stats": [{"id": "a", "kind": "text"}]})", "\"int\" or \"float\"");
    requireRefused(R"({"version": 1, "achievements": [{"id": "X"}, {"id": "X"}]})", "'X' is listed twice");
    requireRefused(
        R"({"version": 1, "achievements": [{"id": "X", "unlock": {"stat": "none", "atLeast": 1}}]})",
        "'X' unlocks by a \"stat\"");
    requireRefused(
        R"({"version": 1, "stats": [{"id": "a"}], "achievements": [{"id": "X", "unlock": {"stat": "a"}}]})",
        "number \"atLeast\"");
}

TEST_CASE("AchievementsFile: unlocks what its stat has reached, once, and stores the stats",
          "[assets][achievements]") {
    const AchievementsFile file = parsed(kGame);
    platform::FakeServices services;

    CHECK(file.unlockReached(services) == 0); // no stat set yet
    services.setStat("goblins", 1);
    services.setStat("distance", 42.0F);
    services.clearCalls();

    CHECK(file.unlockReached(services) == 1);
    CHECK(services.calls().size() == 2);
    CHECK(services.calls()[0] == "unlockAchievement ACH_FIRST_GOBLIN");
    CHECK(services.calls()[1] == "storeStats");

    CHECK(file.unlockReached(services) == 0); // unlocked already
    services.setStat("goblins", 250);
    services.setStat("distance", 42.5F);
    CHECK(file.unlockReached(services) == 2);
    CHECK(services.isAchievementUnlocked("ACH_HUNDRED") == true);
    CHECK(services.isAchievementUnlocked("ACH_MARATHON") == true);
    CHECK(services.isAchievementUnlocked("ACH_WIN") == false);
    CHECK(services.storeCount() == 2);
}

TEST_CASE("AchievementsFile: services that do not know achievements are left alone",
          "[assets][achievements]") {
    const AchievementsFile file = parsed(kGame);
    platform::NullServices none;
    CHECK(file.unlockReached(none) == 0);
}
