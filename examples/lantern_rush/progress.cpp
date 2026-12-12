#include "progress.hpp"

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

namespace lantern {

using teserra::f32;
using teserra::f64;
using teserra::i64;
using teserra::u32;
using teserra::usize;
using teserra::assets::JsonValue;
using teserra::assets::JsonWriter;

namespace {

// The most a number of the file may be: far past what a player reaches, so that an edited file cannot
// overflow what is added to it.
constexpr u32 kMostCount = 1'000'000'000U;
constexpr f64 kMostSeconds = 1.0e9;

u32 countOf(JsonValue value, u32 fallback = 0) {
    const std::optional<i64> number = value.asInt();
    if (!number) {
        return fallback;
    }
    return static_cast<u32>(std::clamp<i64>(*number, 0, kMostCount));
}

f32 realOf(JsonValue value, f32 fallback, f32 low, f32 high) {
    const std::optional<teserra::f64> number = value.asNumber();
    if (!number || !std::isfinite(*number)) {
        return fallback;
    }
    return static_cast<f32>(std::clamp(*number, static_cast<f64>(low), static_cast<f64>(high)));
}

} // namespace

void writeProgress(JsonWriter& json, const Progress& progress) {
    json.key("embers").integer(progress.embers);
    json.key("perks").beginObject();
    for (usize i = 0; i < kPerkCount; ++i) {
        json.key(kPerks[i].key).integer(progress.perks[i]);
    }
    json.endObject();
    json.key("reached").beginObject();
    for (usize i = 0; i < kMilestoneCount; ++i) {
        json.key(kMilestones[i].key).boolean(progress.reached[i]);
    }
    json.endObject();
    json.key("lantern").integer(progress.lantern);
    const Records& records = progress.records;
    json.key("records").beginObject();
    json.key("bestSeconds").number(static_cast<f64>(records.bestSeconds));
    json.key("mostKills").integer(records.mostKills);
    json.key("totalSeconds").number(records.totalSeconds);
    json.key("rounds").integer(records.rounds);
    json.key("totalKills").integer(records.totalKills);
    json.key("chiefs").integer(records.chiefs);
    // By Upgrade, in its order: new cards go at the end of the enum, so older files stay right.
    json.key("weaponKills").beginArray();
    for (const u32 kills : records.weaponKills) {
        json.integer(kills);
    }
    json.endArray();
    json.endObject();
    json.key("settings").beginObject();
    json.key("music").number(static_cast<f64>(progress.musicVolume));
    json.key("effects").number(static_cast<f64>(progress.effectsVolume));
    json.key("muted").boolean(progress.muted);
    json.key("fog").boolean(progress.fog);
    json.key("fullscreen").boolean(progress.fullscreen);
    json.endObject();
}

Progress readProgress(JsonValue root, i64 /*version*/) {
    Progress progress;
    progress.embers = countOf(root["embers"]);
    const JsonValue perks = root["perks"];
    for (usize i = 0; i < kPerkCount; ++i) {
        progress.perks[i] = std::min(countOf(perks[kPerks[i].key]), kPerks[i].maxLevel);
    }
    const JsonValue reached = root["reached"];
    for (usize i = 0; i < kMilestoneCount; ++i) {
        progress.reached[i] = reached[kMilestones[i].key].asBool().value_or(false);
    }
    // A lantern that is not unlocked (a file edited by hand) is not used.
    const u32 lantern = countOf(root["lantern"]);
    progress.lantern = lanternUnlocked(progress, lantern) ? lantern : 0;
    const JsonValue records = root["records"];
    progress.records.bestSeconds = realOf(records["bestSeconds"], 0.0F, 0.0F, static_cast<f32>(kMostSeconds));
    progress.records.mostKills = countOf(records["mostKills"]);
    progress.records.totalSeconds =
        std::clamp(records["totalSeconds"].asNumber().value_or(0.0), 0.0, kMostSeconds);
    progress.records.rounds = countOf(records["rounds"]);
    progress.records.totalKills = countOf(records["totalKills"]);
    progress.records.chiefs = countOf(records["chiefs"]);
    usize index = 0;
    records["weaponKills"].forEach([&](JsonValue kills) {
        if (index < progress.records.weaponKills.size()) {
            progress.records.weaponKills[index++] = countOf(kills);
        }
    });
    const JsonValue settings = root["settings"];
    progress.musicVolume = realOf(settings["music"], progress.musicVolume, 0.0F, 1.0F);
    progress.effectsVolume = realOf(settings["effects"], progress.effectsVolume, 0.0F, 1.0F);
    progress.muted = settings["muted"].asBool().value_or(false);
    progress.fog = settings["fog"].asBool().value_or(true);
    progress.fullscreen = settings["fullscreen"].asBool().value_or(false);
    return progress;
}

} // namespace lantern
