#include <teserra/assets/achievements_file.hpp>

#include <teserra/assets/json.hpp>

#include <algorithm>
#include <format>
#include <utility>
#include <variant>

namespace teserra::assets {

namespace {

// The value of a stat as a number to compare with a rule.
f64 numberOf(const platform::StatValue& value) {
    return std::visit([](auto number) { return static_cast<f64>(number); }, value);
}

// The id and name of an entry of "stats" or "achievements"; `what` names the entry in errors.
Result<std::pair<std::string, std::string>> readIdAndName(const JsonValue& entry, std::string_view what) {
    const std::optional<std::string_view> id = entry["id"].asString();
    if (!entry.isObject() || !id || id->empty()) {
        return fail(ErrorCode::InvalidData, Module::Assets, "An achievements file's {} has no \"id\"", what);
    }
    return std::pair{std::string(*id), std::string(entry["name"].asString().value_or(*id))};
}

} // namespace

Result<AchievementsFile> AchievementsFile::parse(std::string_view json) {
    Result<JsonDocument> parsed = JsonDocument::parse(json);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Assets, "An achievements file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kAchievementsFileVersion) {
        return fail(ErrorCode::InvalidData, Module::Assets,
                    "An achievements file is an object with \"version\" {}", kAchievementsFileVersion);
    }

    AchievementsFile file;
    std::optional<Error> failure;
    root["stats"].forEach([&](const JsonValue& entry) {
        Result<std::pair<std::string, std::string>> named = readIdAndName(entry, "stat");
        if (!named) {
            failure = std::move(named).error();
            return false;
        }
        auto& [id, name] = *named;
        const std::string_view kind = entry["kind"].asString().value_or("int");
        if (kind != "int" && kind != "float") {
            failure = fail(ErrorCode::InvalidData, Module::Assets,
                           "The stat '{}' has the kind '{}': a stat is \"int\" or \"float\"", id, kind)
                          .value();
            return false;
        }
        if (file.findStat(id) != nullptr) {
            failure =
                fail(ErrorCode::InvalidData, Module::Assets, "The stat '{}' is listed twice", id).value();
            return false;
        }
        file.m_stats.push_back(StatDefinition{.id = std::move(id),
                                              .name = std::move(name),
                                              .kind = kind == "int" ? StatKind::Int : StatKind::Float});
        return true;
    });
    if (failure) {
        return Unexpected(std::move(*failure));
    }

    root["achievements"].forEach([&](const JsonValue& entry) {
        Result<std::pair<std::string, std::string>> named = readIdAndName(entry, "achievement");
        if (!named) {
            failure = std::move(named).error();
            return false;
        }
        auto& [id, name] = *named;
        if (file.findAchievement(id) != nullptr) {
            failure = fail(ErrorCode::InvalidData, Module::Assets, "The achievement '{}' is listed twice", id)
                          .value();
            return false;
        }
        AchievementDefinition definition{.id = std::move(id),
                                         .name = std::move(name),
                                         .description =
                                             std::string(entry["description"].asString().value_or("")),
                                         .hidden = entry["hidden"].asBool().value_or(false)};
        if (const JsonValue unlock = entry["unlock"]; unlock.exists()) {
            const std::optional<std::string_view> stat = unlock["stat"].asString();
            const std::optional<f64> atLeast = unlock["atLeast"].asNumber();
            if (!stat || file.findStat(*stat) == nullptr || !atLeast) {
                failure =
                    fail(ErrorCode::InvalidData, Module::Assets,
                         "The achievement '{}' unlocks by a \"stat\" of the file and a number \"atLeast\"",
                         definition.id)
                        .value();
                return false;
            }
            definition.unlock = UnlockRule{.stat = std::string(*stat), .atLeast = *atLeast};
        }
        file.m_achievements.push_back(std::move(definition));
        return true;
    });
    if (failure) {
        return Unexpected(std::move(*failure));
    }
    return file;
}

const AchievementDefinition* AchievementsFile::findAchievement(std::string_view id) const noexcept {
    const auto found = std::ranges::find_if(
        m_achievements, [id](const AchievementDefinition& entry) { return entry.id == id; });
    return found != m_achievements.end() ? &*found : nullptr;
}

const StatDefinition* AchievementsFile::findStat(std::string_view id) const noexcept {
    const auto found =
        std::ranges::find_if(m_stats, [id](const StatDefinition& entry) { return entry.id == id; });
    return found != m_stats.end() ? &*found : nullptr;
}

bool AchievementsFile::hasRules() const noexcept {
    return std::ranges::any_of(m_achievements,
                               [](const AchievementDefinition& entry) { return entry.unlock.has_value(); });
}

u32 AchievementsFile::unlockReached(platform::Services& services) const {
    u32 unlocked = 0;
    for (const AchievementDefinition& achievement : m_achievements) {
        // No rule, unlocked already, or not known to the services yet.
        if (!achievement.unlock || services.isAchievementUnlocked(achievement.id).value_or(true)) {
            continue;
        }
        const std::optional<platform::StatValue> value = services.stat(achievement.unlock->stat);
        if (value && numberOf(*value) >= achievement.unlock->atLeast) {
            services.unlockAchievement(achievement.id);
            ++unlocked;
        }
    }
    if (unlocked != 0) {
        services.storeStats();
    }
    return unlocked;
}

} // namespace teserra::assets
