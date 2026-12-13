#pragma once

// What a player keeps between rounds (#443): embers to spend on permanent perks, unlocks from milestones,
// records and the menus' settings. Here the rules as numbers and plain functions, tested on their own
// (progress_test.cpp); progress.cpp reads and writes the save file; gameplay and the menus use them.

#include <teserra/core/types.hpp>

#include "balance.hpp"

#include <array>
#include <string_view>

namespace lantern {

/// The version of the save file's layout. Bump it when a member changes meaning, and read the older layouts.
inline constexpr teserra::i64 kProgressVersion = 1;

// --- The shop
// -----------------------------------------------------------------------------------------------

/// What the shop sells: each can be bought a few times.
enum class Perk : teserra::u8 {
    Vitality,
    Rerolls,
    HeadStart,
    Count
};
inline constexpr teserra::usize kPerkCount = static_cast<teserra::usize>(Perk::Count);

struct PerkSpec {
    std::string_view name;
    std::string_view detail;
    /// A key in the save file.
    std::string_view key;
    teserra::u32 maxLevel = 1;
    /// The price of the first level; level n costs n times as much.
    teserra::u32 price = 100;
};

inline constexpr std::array<PerkSpec, kPerkCount> kPerks{{
    {.name = "Vitality",
     .detail = "+10 health at the start of a round",
     .key = "vitality",
     .maxLevel = 5,
     .price = 80},
    {.name = "Second chances",
     .detail = "+1 reroll on every card screen",
     .key = "rerolls",
     .maxLevel = 2,
     .price = 250},
    {.name = "Head start",
     .detail = "begin with the fire spirits, then the shockwave",
     .key = "headStart",
     .maxLevel = 2,
     .price = 200},
}};

inline constexpr teserra::f32 kVitalityHealth = 10.0F;

/// What it costs to buy the next level of a perk that is at `level`; 0 once it is at its last.
[[nodiscard]] constexpr teserra::u32 perkPrice(Perk perk, teserra::u32 level) {
    const PerkSpec& spec = kPerks[static_cast<teserra::usize>(perk)];
    return level >= spec.maxLevel ? 0 : spec.price * (level + 1);
}

/// The cards a Head start of `level` gives at the start of a round, in the order they are taken.
[[nodiscard]] constexpr std::array<Upgrade, 2> headStartCards(teserra::u32 level) {
    return {level >= 1 ? Upgrade::Embers : Upgrade::Count, level >= 2 ? Upgrade::Pulse : Upgrade::Count};
}

// --- Milestones and what they unlock
// ----------------------------------------------------------------------

/// The goals of the rounds: each unlocks a card and a color of the bearer's lantern.
enum class Milestone : teserra::u8 {
    Survive,
    Banish,
    Slayer,
    Count
};
inline constexpr teserra::usize kMilestoneCount = static_cast<teserra::usize>(Milestone::Count);

struct MilestoneSpec {
    std::string_view goal;
    /// A key in the save file.
    std::string_view key;
    Upgrade card = Upgrade::Count;
    std::string_view lantern;
    teserra::Color color{};
};

inline constexpr teserra::f32 kSurviveSeconds = 300.0F;
/// A round shorter than this is not counted: a click on the wrong button is no round.
inline constexpr teserra::f32 kShortestRound = 5.0F;
inline constexpr teserra::u32 kSlayerKills = 1000;

inline constexpr std::array<MilestoneSpec, kMilestoneCount> kMilestones{{
    {.goal = "Survive 5 minutes",
     .key = "survive",
     .card = Upgrade::Shield,
     .lantern = "Moss",
     .color = {.r = 0.45F, .g = 1.0F, .b = 0.35F, .a = 1.0F}},
    {.goal = "Banish a Goblin Chief",
     .key = "banish",
     .card = Upgrade::Ghost,
     .lantern = "Violet",
     .color = {.r = 0.75F, .g = 0.4F, .b = 1.0F, .a = 1.0F}},
    {.goal = "Take down 1,000 goblins",
     .key = "slayer",
     .card = Upgrade::Bomb,
     .lantern = "Azure",
     .color = {.r = 0.35F, .g = 0.75F, .b = 1.0F, .a = 1.0F}},
}};

/// The lantern a bearer starts with, which every player has.
inline constexpr std::string_view kGoldLantern = "Gold";
inline constexpr teserra::Color kGoldLanternColor{.r = 1.0F, .g = 0.72F, .b = 0.38F, .a = 1.0F};
/// The lanterns there are: gold, then one for each milestone.
inline constexpr teserra::usize kLanternCount = kMilestoneCount + 1;

// --- What is kept
// -----------------------------------------------------------------------------------------------

struct Records {
    teserra::f32 bestSeconds = 0.0F;
    teserra::u32 mostKills = 0;
    teserra::f64 totalSeconds = 0.0;
    teserra::u32 rounds = 0;
    teserra::u32 totalKills = 0;
    teserra::u32 chiefs = 0;
    /// Goblins felled by each card (by Upgrade); a hit of the plain arrows counts for Upgrade::Damage.
    std::array<teserra::u32, kUpgradeCount> weaponKills{};
};

struct Progress {
    teserra::u32 embers = 0;
    std::array<teserra::u32, kPerkCount> perks{};
    std::array<bool, kMilestoneCount> reached{};
    /// The lantern in use: 0 is gold, n is the one of milestone n - 1.
    teserra::u32 lantern = 0;
    Records records{};
    // The menus' settings.
    teserra::f32 musicVolume = 0.7F;
    teserra::f32 effectsVolume = 1.0F;
    bool muted = false;
    bool fog = true;
    bool fullscreen = false;
    /// Something changed that is not saved yet; not part of the file.
    bool dirty = false;

    [[nodiscard]] teserra::u32 perk(Perk of) const noexcept { return perks[static_cast<teserra::usize>(of)]; }
};

/// What a finished round counts for.
struct RoundResult {
    teserra::f32 seconds = 0.0F;
    teserra::u32 kills = 0;
    teserra::u32 chiefs = 0;
    std::array<teserra::u32, kUpgradeCount> weaponKills{};
};

/// What a finished round gave, for the game-over screen.
struct RoundReport {
    teserra::u32 embers = 0;
    std::array<bool, kMilestoneCount> unlocked{};
    bool bestTime = false;
    bool mostKills = false;
};

/// The embers a round is worth: one for every 6 seconds, one for every 10 goblins and 40 for each Goblin
/// Chief banished.
[[nodiscard]] constexpr teserra::u32 embersEarned(teserra::f32 seconds, teserra::u32 kills,
                                                  teserra::u32 chiefs) {
    return static_cast<teserra::u32>(std::max(seconds, 0.0F) / 6.0F) + (kills / 10) + (chiefs * 40);
}

/// Buys the next level of `perk` if there is one left and the embers are there; false if not.
[[nodiscard]] inline bool buyPerk(Progress& progress, Perk perk) {
    const teserra::u32 level = progress.perk(perk);
    const teserra::u32 price = perkPrice(perk, level);
    if (price == 0 || progress.embers < price) {
        return false;
    }
    progress.embers -= price;
    ++progress.perks[static_cast<teserra::usize>(perk)];
    progress.dirty = true;
    return true;
}

/// Counts a round: its embers, its records and the milestones it reaches.
[[nodiscard]] inline RoundReport finishRound(Progress& progress, const RoundResult& round) {
    RoundReport report;
    report.embers = embersEarned(round.seconds, round.kills, round.chiefs);
    progress.embers += report.embers;
    Records& records = progress.records;
    report.bestTime = round.seconds > records.bestSeconds;
    report.mostKills = round.kills > records.mostKills;
    records.bestSeconds = std::max(records.bestSeconds, round.seconds);
    records.mostKills = std::max(records.mostKills, round.kills);
    records.totalSeconds += static_cast<teserra::f64>(round.seconds);
    records.totalKills += round.kills;
    records.chiefs += round.chiefs;
    ++records.rounds;
    for (teserra::usize i = 0; i < kUpgradeCount; ++i) {
        records.weaponKills[i] += round.weaponKills[i];
    }
    const std::array<bool, kMilestoneCount> met{round.seconds >= kSurviveSeconds, round.chiefs > 0,
                                                records.totalKills >= kSlayerKills};
    for (teserra::usize i = 0; i < kMilestoneCount; ++i) {
        if (met[i] && !progress.reached[i]) {
            progress.reached[i] = true;
            report.unlocked[i] = true;
        }
    }
    progress.dirty = true;
    return report;
}

/// Whether lantern `index` (0 is gold) is unlocked.
[[nodiscard]] constexpr bool lanternUnlocked(const Progress& progress, teserra::u32 index) {
    return index == 0 || (index <= kMilestoneCount && progress.reached[index - 1]);
}

/// The color of lantern `index`; gold for an index there is none of.
[[nodiscard]] constexpr teserra::Color lanternColor(teserra::u32 index) {
    return index >= 1 && index <= kMilestoneCount ? kMilestones[index - 1].color : kGoldLanternColor;
}

/// The name of lantern `index`.
[[nodiscard]] constexpr std::string_view lanternName(teserra::u32 index) {
    return index >= 1 && index <= kMilestoneCount ? kMilestones[index - 1].lantern : kGoldLantern;
}

/// The next unlocked lantern after the one in use, wrapping to gold.
[[nodiscard]] constexpr teserra::u32 nextLantern(const Progress& progress) {
    for (teserra::u32 step = 1; step <= kLanternCount; ++step) {
        const teserra::u32 index = (progress.lantern + step) % static_cast<teserra::u32>(kLanternCount);
        if (lanternUnlocked(progress, index)) {
            return index;
        }
    }
    return 0;
}

/// Which cards a level-up leaves out: those of the milestones not reached yet.
[[nodiscard]] constexpr std::array<bool, kUpgradeCount> lockedCards(const Progress& progress) {
    std::array<bool, kUpgradeCount> locked{};
    for (teserra::usize i = 0; i < kMilestoneCount; ++i) {
        if (!progress.reached[i]) {
            locked[static_cast<teserra::usize>(kMilestones[i].card)] = true;
        }
    }
    return locked;
}

/// The name of the card, without what it does: "Fire spirits" of "Fire spirits: one more flame...".
[[nodiscard]] constexpr std::string_view cardName(Upgrade upgrade) {
    const std::string_view text = kUpgrades[static_cast<teserra::usize>(upgrade)].text;
    const std::string_view::size_type colon = text.find(':');
    return colon == std::string_view::npos ? text : text.substr(0, colon);
}

// --- The file
// -------------------------------------------------------------------------------------------------

} // namespace lantern

namespace teserra::assets {
class JsonValue;
class JsonWriter;
} // namespace teserra::assets

namespace lantern {

/// Writes `progress` as the members of the save file's object (after its "version").
void writeProgress(teserra::assets::JsonWriter& json, const Progress& progress);

/// Reads a save file's root, saved with `version`. A member that is missing or of the wrong type keeps its
/// default, and numbers are clamped to what the game allows, so an edited file can break nothing.
[[nodiscard]] Progress readProgress(teserra::assets::JsonValue root, teserra::i64 version);

} // namespace lantern
