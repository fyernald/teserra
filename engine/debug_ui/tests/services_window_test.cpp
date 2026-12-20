// The services window (#608): the rows of the services, of the achievements and of the stats as the services
// report them, and the window drawing with a file and without one.

#include <teserra/debug_ui/services_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;

namespace {

assets::AchievementsFile gameFile() {
    Result<assets::AchievementsFile> file = assets::AchievementsFile::parse(R"({"version": 1,
      "stats": [{"id": "goblins", "name": "Goblins defeated"}, {"id": "distance", "kind": "float"}],
      "achievements": [
        {"id": "ACH_FIVE", "name": "Five goblins", "description": "Defeat five goblins.",
         "unlock": {"stat": "goblins", "atLeast": 5}},
        {"id": "ACH_SECRET", "hidden": true}]})");
    REQUIRE(file.has_value());
    return std::move(*file);
}

} // namespace

TEST_CASE("Services window: lists each service with its status, player and overlay", "[debug_ui][services]") {
    platform::ServiceSet services;
    auto store = std::make_unique<platform::FakeServices>("store");
    store->setUser(platform::ServiceUser{.name = "Ada", .id = "42"});
    store->setOverlayActive(true);
    auto chat = std::make_unique<platform::FakeServices>("chat");
    chat->setStatus(platform::ServiceStatus::Offline);
    services.add(std::move(store));
    services.add(std::move(chat));

    std::vector<ServiceRow> rows;
    listServices(services, rows);

    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "store");
    CHECK(rows[0].connected);
    CHECK(rows[0].user == "Ada (42)");
    CHECK(rows[0].overlayActive);
    CHECK(rows[1].name == "chat");
    CHECK_FALSE(rows[1].connected);
    CHECK(rows[1].user.empty());

    listServices(platform::ServiceSet{}, rows);
    CHECK(rows.empty());
}

TEST_CASE("Services window: lists achievements and stats as the services report them",
          "[debug_ui][services]") {
    const assets::AchievementsFile file = gameFile();
    platform::FakeServices services;
    services.setStat("goblins", 7);
    services.unlockAchievement("ACH_FIVE");

    std::vector<AchievementRow> achievements;
    listAchievements(file, services, achievements);
    REQUIRE(achievements.size() == 2);
    CHECK(achievements[0].name == "Five goblins");
    CHECK(achievements[0].rule == "goblins >= 5");
    CHECK(achievements[0].unlocked == true);
    CHECK(achievements[1].hidden);
    CHECK(achievements[1].rule.empty());
    CHECK(achievements[1].unlocked == false);

    std::vector<StatRow> stats;
    listStats(file, services, stats);
    REQUIRE(stats.size() == 2);
    CHECK(stats[0].name == "Goblins defeated");
    CHECK(stats[0].value == "7");
    CHECK(stats[1].value == "?");

    platform::NullServices none;
    listAchievements(file, none, achievements);
    CHECK_FALSE(achievements[0].unlocked.has_value());
}

TEST_CASE("Services window: draws with services and a file, and without either", "[debug_ui][services]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    platform::ServiceSet services;
    services.add(std::make_unique<platform::FakeServices>());
    const assets::AchievementsFile file = gameFile();
    const assets::AchievementsFile empty;
    ServicesWindow window;
    platform::ServiceSet empties;
    bool full = true;
    debugUi->addWindow("Services", [&] { window.draw(full ? services : empties, full ? file : empty); });
    for (int frameIndex = 0; frameIndex < 3; ++frameIndex) {
        full = frameIndex < 2;
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
}
