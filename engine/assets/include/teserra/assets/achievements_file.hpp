#pragma once

// A game's achievements and stats (ADR-0046, docs/architecture/platform-abstraction.md#achievements): a
// `.tachieve` file, JSON inside, with the store's ids, the names to show and rules that unlock an
// achievement when a stat reaches a value, so a game that counts goblins only sets the stat.
//
//     {
//       "version": 1,
//       "stats": [{"id": "goblins", "name": "Goblins defeated", "kind": "int"}],
//       "achievements": [{"id": "ACH_FIRST_GOBLIN", "name": "First blood", "description": "Defeat a goblin.",
//                         "unlock": {"stat": "goblins", "atLeast": 1}}]
//     }

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/services.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

/// The version of the achievements file; its "version" member.
inline constexpr i64 kAchievementsFileVersion = 1;

/// The kind of a stat's value, as the store declares it.
enum class StatKind : u8 {
    Int,   ///< "int": a whole number (platform::StatValue holds an i32).
    Float, ///< "float": a number with a fraction (an f32).
};

/// A stat the game sets, such as goblins defeated.
struct StatDefinition {
    std::string id{};              ///< The store's id.
    std::string name{};            ///< What it counts, for people; the id when the file gives none.
    StatKind kind = StatKind::Int; ///< Whether it holds whole numbers or fractions.

    /// Equal when every member is.
    friend bool operator==(const StatDefinition&, const StatDefinition&) = default;
};

/// When an achievement unlocks by itself: once the stat `stat` is at least `atLeast`.
struct UnlockRule {
    std::string stat{}; ///< The id of a stat of the same file.
    f64 atLeast = 0.0;  ///< The value the stat must reach.

    /// Equal when every member is.
    friend bool operator==(const UnlockRule&, const UnlockRule&) = default;
};

/// An achievement of the game.
struct AchievementDefinition {
    std::string id{};                   ///< The store's id.
    std::string name{};                 ///< Its title, for people; the id when the file gives none.
    std::string description{};          ///< How to earn it.
    bool hidden = false;                ///< Shown only once unlocked, as stores do with secret achievements.
    std::optional<UnlockRule> unlock{}; ///< Unlocks it by a stat; without it the game unlocks it by a call.

    /// Equal when every member is.
    friend bool operator==(const AchievementDefinition&, const AchievementDefinition&) = default;
};

/// The achievements and stats of a game, as an achievements file lists them.
class AchievementsFile {
public:
    /// Reads the text of a `.tachieve` file. Errors: InvalidData, naming what is wrong: not JSON, another
    /// version, an entry without an "id", an id given twice, a stat of another "kind" than "int" or "float",
    /// or a rule whose "stat" is not a stat of the file or whose "atLeast" is not a number. Members the
    /// engine does not know are ignored.
    [[nodiscard]] static Result<AchievementsFile> parse(std::string_view json);

    /// The achievements, in the file's order.
    [[nodiscard]] std::span<const AchievementDefinition> achievements() const noexcept {
        return m_achievements;
    }
    /// The stats, in the file's order.
    [[nodiscard]] std::span<const StatDefinition> stats() const noexcept { return m_stats; }
    /// The achievement `id`, or null.
    [[nodiscard]] const AchievementDefinition* findAchievement(std::string_view id) const noexcept;
    /// The stat `id`, or null.
    [[nodiscard]] const StatDefinition* findStat(std::string_view id) const noexcept;
    /// Whether any achievement has a rule.
    [[nodiscard]] bool hasRules() const noexcept;

    /// Unlocks, through `services`, every achievement with a rule whose stat has reached its value and that
    /// the services do not report unlocked, then stores the stats once if it unlocked any, so the store shows
    /// them. Returns how many it unlocked. A stat or an achievement the services do not know yet (Steam
    /// before the player's stats have come) is skipped until a later call.
    u32 unlockReached(platform::Services& services) const;

private:
    std::vector<AchievementDefinition> m_achievements;
    std::vector<StatDefinition> m_stats;
};

} // namespace teserra::assets
