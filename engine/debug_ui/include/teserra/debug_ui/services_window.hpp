#pragma once

// The debug UI's services window (#608, ADR-0046): the stores and clients the game talks to, with their
// status, the player and the overlay, then the game's achievements and stats as the services report them,
// with buttons to unlock and lock an achievement while testing.
//
//   ServicesWindow window;
//   debugUi.addWindow("Services", [&] { window.draw(app.services(), app.achievements()); });

#include <teserra/assets/achievements_file.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/services.hpp>

#include <optional>
#include <string>
#include <vector>

namespace teserra::debugui {

/// A row of the services window's first table: one service.
struct ServiceRow {
    std::string name;       ///< The service's name().
    bool connected = false; ///< Whether its status() is Connected.
    /// The player's name and id, such as "Ada (76561197960287930)"; empty without one.
    std::string user;
    bool overlayActive = false; ///< Whether its overlay is open.
};

/// A row of the achievements table.
struct AchievementRow {
    std::string id;          ///< The store's id.
    std::string name;        ///< The title of the file.
    std::string description; ///< How to earn it.
    bool hidden = false;     ///< A secret achievement.
    /// Unlocked as the services report it; empty when no service knows the achievement.
    std::optional<bool> unlocked;
    /// The rule as text, such as "goblins >= 5"; empty without one.
    std::string rule;
};

/// A row of the stats table.
struct StatRow {
    std::string id;   ///< The store's id.
    std::string name; ///< What it counts.
    /// The value as the services report it, such as "12" or "2.50"; "?" when no service knows the stat.
    std::string value;
};

/// The rows of the services of `services`, in the order they were added, into `rows` (whose memory is
/// reused).
void listServices(const platform::ServiceSet& services, std::vector<ServiceRow>& rows);
/// The rows of the achievements of `file`, as `services` reports them, into `rows`.
void listAchievements(const assets::AchievementsFile& file, const platform::Services& services,
                      std::vector<AchievementRow>& rows);
/// The rows of the stats of `file`, as `services` reports them, into `rows`.
void listStats(const assets::AchievementsFile& file, const platform::Services& services,
               std::vector<StatRow>& rows);

/// The services window's state: its rows.
class ServicesWindow {
public:
    /// Draws into the current ImGui window a table of the services, then the achievements of `file` with
    /// their state and an Unlock or Lock button each (which call `services` and store the stats), then the
    /// stats with their values. Without a file it says how to give one.
    void draw(platform::ServiceSet& services, const assets::AchievementsFile& file);

private:
    std::vector<ServiceRow> m_services;
    std::vector<AchievementRow> m_achievements;
    std::vector<StatRow> m_stats;
};

} // namespace teserra::debugui
