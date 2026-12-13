// What a player keeps (#443): the shop, the embers a round is worth, the milestones, and the save file.

#include "progress.hpp"

#include <teserra/assets/json.hpp>
#include <teserra/assets/save_data.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <string>

using namespace lantern;
using Catch::Matchers::WithinAbs;

TEST_CASE("Lantern Rush: a round is worth embers for its time, kills and chiefs",
          "[lantern_rush][progress]") {
    CHECK(embersEarned(0.0F, 0, 0) == 0);
    CHECK(embersEarned(60.0F, 0, 0) == 10);
    CHECK(embersEarned(0.0F, 95, 0) == 9);
    CHECK(embersEarned(0.0F, 0, 2) == 80);
    CHECK(embersEarned(300.0F, 600, 1) == 50 + 60 + 40);
    CHECK(embersEarned(-5.0F, 0, 0) == 0);
}

TEST_CASE("Lantern Rush: a perk costs more for each level and ends at its last", "[lantern_rush][progress]") {
    CHECK(perkPrice(Perk::Vitality, 0) == 80);
    CHECK(perkPrice(Perk::Vitality, 1) == 160);
    CHECK(perkPrice(Perk::Vitality, 4) == 400);
    CHECK(perkPrice(Perk::Vitality, 5) == 0);
    CHECK(perkPrice(Perk::Rerolls, 2) == 0);
    for (const PerkSpec& spec : kPerks) {
        CHECK(spec.maxLevel >= 1);
        CHECK(spec.price > 0);
    }
}

TEST_CASE("Lantern Rush: buying a perk spends the embers", "[lantern_rush][progress]") {
    Progress progress;
    progress.embers = 100;

    CHECK(buyPerk(progress, Perk::Vitality));
    CHECK(progress.embers == 20);
    CHECK(progress.perk(Perk::Vitality) == 1);
    CHECK(progress.dirty);

    // 20 embers do not buy the next level, which costs 160, and nothing changes.
    progress.dirty = false;
    CHECK_FALSE(buyPerk(progress, Perk::Vitality));
    CHECK(progress.embers == 20);
    CHECK(progress.perk(Perk::Vitality) == 1);
    CHECK_FALSE(progress.dirty);
}

TEST_CASE("Lantern Rush: a perk at its last level cannot be bought", "[lantern_rush][progress]") {
    Progress progress;
    progress.embers = 100'000;
    progress.perks[static_cast<std::size_t>(Perk::Rerolls)] =
        kPerks[static_cast<std::size_t>(Perk::Rerolls)].maxLevel;

    CHECK_FALSE(buyPerk(progress, Perk::Rerolls));
    CHECK(progress.embers == 100'000);
}

TEST_CASE("Lantern Rush: a head start gives cards in order", "[lantern_rush][progress]") {
    CHECK(headStartCards(0)[0] == Upgrade::Count);
    CHECK(headStartCards(1)[0] == Upgrade::Embers);
    CHECK(headStartCards(1)[1] == Upgrade::Count);
    CHECK(headStartCards(2)[1] == Upgrade::Pulse);
}

TEST_CASE("Lantern Rush: a finished round adds its embers and records", "[lantern_rush][progress]") {
    Progress progress;
    RoundResult round{.seconds = 120.0F, .kills = 200, .chiefs = 0};
    round.weaponKills[static_cast<std::size_t>(Upgrade::Damage)] = 150;
    round.weaponKills[static_cast<std::size_t>(Upgrade::Embers)] = 50;

    const RoundReport report = finishRound(progress, round);

    CHECK(report.embers == 20 + 20);
    CHECK(progress.embers == 40);
    CHECK(report.bestTime);
    CHECK(report.mostKills);
    CHECK(progress.records.bestSeconds == 120.0F);
    CHECK(progress.records.mostKills == 200);
    CHECK(progress.records.rounds == 1);
    CHECK(progress.records.totalKills == 200);
    CHECK(progress.records.weaponKills[static_cast<std::size_t>(Upgrade::Damage)] == 150);
    CHECK(progress.dirty);

    // A shorter round with fewer kills keeps the bests and adds to the totals.
    const RoundReport later = finishRound(progress, {.seconds = 60.0F, .kills = 30});
    CHECK_FALSE(later.bestTime);
    CHECK_FALSE(later.mostKills);
    CHECK(progress.records.bestSeconds == 120.0F);
    CHECK(progress.records.mostKills == 200);
    CHECK(progress.records.rounds == 2);
    CHECK(progress.records.totalKills == 230);
    CHECK_THAT(progress.records.totalSeconds, WithinAbs(180.0, 0.001));
}

TEST_CASE("Lantern Rush: milestones unlock once, each by its own goal", "[lantern_rush][progress]") {
    Progress progress;

    const RoundReport none = finishRound(progress, {.seconds = 299.0F, .kills = 10});
    CHECK_FALSE(none.unlocked[0]);
    CHECK_FALSE(none.unlocked[1]);
    CHECK_FALSE(none.unlocked[2]);

    const RoundReport survived = finishRound(progress, {.seconds = 300.0F, .kills = 10});
    CHECK(survived.unlocked[static_cast<std::size_t>(Milestone::Survive)]);
    CHECK(progress.reached[static_cast<std::size_t>(Milestone::Survive)]);
    CHECK_FALSE(progress.reached[static_cast<std::size_t>(Milestone::Banish)]);

    // Reached already: not reported again.
    const RoundReport again = finishRound(progress, {.seconds = 400.0F, .kills = 10, .chiefs = 1});
    CHECK_FALSE(again.unlocked[static_cast<std::size_t>(Milestone::Survive)]);
    CHECK(again.unlocked[static_cast<std::size_t>(Milestone::Banish)]);
}

TEST_CASE("Lantern Rush: a thousand goblins in all unlock the last milestone", "[lantern_rush][progress]") {
    Progress progress;
    RoundReport report = finishRound(progress, {.seconds = 10.0F, .kills = 600});
    CHECK_FALSE(report.unlocked[static_cast<std::size_t>(Milestone::Slayer)]);

    report = finishRound(progress, {.seconds = 10.0F, .kills = 400});

    CHECK(report.unlocked[static_cast<std::size_t>(Milestone::Slayer)]);
}

TEST_CASE("Lantern Rush: a card is left out of level-ups until its milestone is reached",
          "[lantern_rush][progress]") {
    Progress progress;

    std::array<bool, kUpgradeCount> locked = lockedCards(progress);
    CHECK(locked[static_cast<std::size_t>(Upgrade::Shield)]);
    CHECK(locked[static_cast<std::size_t>(Upgrade::Ghost)]);
    CHECK(locked[static_cast<std::size_t>(Upgrade::Bomb)]);
    CHECK_FALSE(locked[static_cast<std::size_t>(Upgrade::Damage)]);
    CHECK_FALSE(locked[static_cast<std::size_t>(Upgrade::Venom)]);

    progress.reached[static_cast<std::size_t>(Milestone::Banish)] = true;
    locked = lockedCards(progress);
    CHECK_FALSE(locked[static_cast<std::size_t>(Upgrade::Ghost)]);
    CHECK(locked[static_cast<std::size_t>(Upgrade::Shield)]);
}

TEST_CASE("Lantern Rush: lanterns unlock with the milestones and cycle through the unlocked",
          "[lantern_rush][progress]") {
    Progress progress;
    CHECK(lanternUnlocked(progress, 0));
    CHECK_FALSE(lanternUnlocked(progress, 1));
    CHECK_FALSE(lanternUnlocked(progress, 3));
    CHECK_FALSE(lanternUnlocked(progress, 4)); // there is none
    CHECK(nextLantern(progress) == 0);

    progress.reached[1] = true;
    progress.reached[2] = true;
    CHECK(lanternUnlocked(progress, 2));
    CHECK(nextLantern(progress) == 2);
    progress.lantern = 2;
    CHECK(nextLantern(progress) == 3);
    progress.lantern = 3;
    CHECK(nextLantern(progress) == 0);

    CHECK(lanternName(0) == "Gold");
    CHECK(lanternName(1) == "Moss");
    CHECK(lanternName(9) == "Gold");
    CHECK(lanternColor(2).b == kMilestones[1].color.b);
    CHECK(lanternColor(9).r == kGoldLanternColor.r);
}

TEST_CASE("Lantern Rush: a card is named by the words before the colon", "[lantern_rush][progress]") {
    CHECK(cardName(Upgrade::Embers) == "Fire spirits");
    CHECK(cardName(Upgrade::Damage) == "Sharp arrows");
}

namespace {

// A player with something of everything.
Progress somePlayer() {
    Progress progress;
    progress.embers = 321;
    progress.perks = {3, 1, 2};
    progress.reached = {true, false, true};
    progress.lantern = 3;
    progress.records.bestSeconds = 412.5F;
    progress.records.mostKills = 777;
    progress.records.totalSeconds = 9000.25;
    progress.records.rounds = 12;
    progress.records.totalKills = 4321;
    progress.records.chiefs = 5;
    progress.records.weaponKills[static_cast<std::size_t>(Upgrade::Storm)] = 99;
    progress.records.weaponKills[kUpgradeCount - 1] = 7;
    progress.musicVolume = 0.3F;
    progress.effectsVolume = 0.9F;
    progress.muted = true;
    progress.fog = false;
    progress.fullscreen = true;
    return progress;
}

// Saves `progress` and loads it back through a file system in memory.
Progress roundTrip(const Progress& progress) {
    teserra::test::MemoryFileSystem files;
    files.addDirectory("/user/lantern");
    teserra::assets::MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/lantern"));
    const teserra::assets::SaveData save{mounts, "user://progress.json"};
    REQUIRE(
        save.save(kProgressVersion, [&](teserra::assets::JsonWriter& json) { writeProgress(json, progress); })
            .has_value());
    const teserra::assets::SaveLoad loaded = save.load();
    REQUIRE(loaded.status == teserra::assets::SaveStatus::Loaded);
    if (!loaded.document) {
        return {};
    }
    return readProgress(loaded.document->root(), loaded.version);
}

} // namespace

TEST_CASE("Lantern Rush: progress is the same after a save and a load", "[lantern_rush][progress]") {
    const Progress saved = somePlayer();

    const Progress loaded = roundTrip(saved);

    CHECK(loaded.embers == 321);
    CHECK(loaded.perks == saved.perks);
    CHECK(loaded.reached == saved.reached);
    CHECK(loaded.lantern == 3);
    CHECK(loaded.records.bestSeconds == 412.5F);
    CHECK(loaded.records.mostKills == 777);
    CHECK_THAT(loaded.records.totalSeconds, WithinAbs(9000.25, 0.0001));
    CHECK(loaded.records.rounds == 12);
    CHECK(loaded.records.totalKills == 4321);
    CHECK(loaded.records.chiefs == 5);
    CHECK(loaded.records.weaponKills == saved.records.weaponKills);
    CHECK(loaded.musicVolume == 0.3F);
    CHECK(loaded.effectsVolume == 0.9F);
    CHECK(loaded.muted);
    CHECK_FALSE(loaded.fog);
    CHECK(loaded.fullscreen);
    CHECK_FALSE(loaded.dirty);
}

TEST_CASE("Lantern Rush: a save of nothing loads as the defaults", "[lantern_rush][progress]") {
    const Progress loaded = roundTrip(Progress{});

    CHECK(loaded.embers == 0);
    CHECK(loaded.lantern == 0);
    CHECK(loaded.musicVolume == 0.7F);
    CHECK(loaded.fog);
    CHECK_FALSE(loaded.fullscreen);
}

TEST_CASE("Lantern Rush: a file that is missing members or edited by hand stays inside the rules",
          "[lantern_rush][progress]") {
    const std::string text =
        R"({"version": 1, "embers": -5, "perks": {"vitality": 99, "rerolls": "many"},)"
        R"( "reached": {"survive": true}, "lantern": 3,)"
        R"( "records": {"bestSeconds": -2, "weaponKills": [1, 2, "x", 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,)"
        R"( 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30]},)"
        R"( "settings": {"music": 7, "effects": -1, "muted": 3}})";
    const teserra::Result<teserra::assets::JsonDocument> document =
        teserra::assets::JsonDocument::parse(text);
    REQUIRE(document.has_value());

    const Progress progress = readProgress(document->root(), 1);

    CHECK(progress.embers == 0);
    CHECK(progress.perk(Perk::Vitality) == kPerks[0].maxLevel);
    CHECK(progress.perk(Perk::Rerolls) == 0);
    CHECK(progress.reached[0]);
    CHECK_FALSE(progress.reached[1]);
    CHECK(progress.lantern == 0); // lantern 3 is not unlocked
    CHECK(progress.records.bestSeconds == 0.0F);
    CHECK(progress.records.weaponKills[0] == 1);
    CHECK(progress.records.weaponKills[2] == 0); // not a number
    CHECK(progress.records.weaponKills[3] == 4);
    CHECK(progress.musicVolume == 1.0F);
    CHECK(progress.effectsVolume == 0.0F);
    CHECK_FALSE(progress.muted);
}
