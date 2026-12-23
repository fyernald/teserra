#pragma once

// Saved display settings (docs/architecture/platform-abstraction.md#window-modes, #615): how the player wants
// the game shown (windowed or fullscreen, on which monitor, at which video mode, with vsync, and how large
// the window is) as JSON, so it survives a restart. The App applies the file before it creates the window.
//
//   engine::App app{{.title = "My game", .userDataName = "my_game", .displaySettingsFile =
//   "user://display.json"}};
//   ...                                        // the player picks fullscreen in a menu:
//   app.applyDisplaySettings({.mode = platform::WindowMode::Fullscreen, .vsync = true});
//   // The App saves the settings when run() ends; app.saveDisplaySettings() saves them at once.

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/assets/save_data.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/window.hpp>

#include <optional>
#include <string_view>

namespace teserra::engine {

/// The version of the display settings file; saved in its "version" member.
inline constexpr i64 kDisplaySettingsVersion = 1;

/// How the game is shown on the player's display.
struct DisplaySettings {
    /// How the window occupies the screen.
    platform::WindowMode mode = platform::WindowMode::Windowed;
    /// The monitor a fullscreen mode covers, an index into Platform::monitors(); nothing is the monitor the
    /// window is on.
    std::optional<u32> monitor{};
    /// The video mode of platform::WindowMode::ExclusiveFullscreen; a size of 0 x 0 is the monitor's own.
    platform::VideoMode videoMode{};
    /// Waits for the display's vertical blank when presenting.
    bool vsync = true;
    /// The size of the window when it is windowed, in screen coordinates; 0 x 0 is AppConfig::windowSize.
    UVec2 windowSize{0U};

    /// Whether every setting is equal.
    friend bool operator==(const DisplaySettings&, const DisplaySettings&) = default;
};

/// The mode as the file writes it: "windowed", "fullscreen" or "exclusive".
[[nodiscard]] std::string_view displayModeToText(platform::WindowMode mode) noexcept;
/// The mode `text` names, or nothing if it is none of those written by displayModeToText().
[[nodiscard]] std::optional<platform::WindowMode> displayModeFromText(std::string_view text) noexcept;

/// Writes `settings` as the members of the JSON object `json` is in: "mode", "monitor" when there is one,
/// "videoMode" for exclusive fullscreen, "vsync" and "windowSize".
void writeDisplaySettings(const DisplaySettings& settings, assets::JsonWriter& json);

/// Settings read from a file, and what was left out.
struct DisplaySettingsRead {
    /// The settings, with what the file left out taken from the base.
    DisplaySettings settings;
    /// Members that were present but not usable (an unknown mode, a size of 0 or beyond 16384 on one side, a
    /// monitor beyond 255): they keep their value from `base`.
    u32 skipped = 0;
};

/// Reads the members of `object` over `base`: each member that is there and usable replaces its field, the
/// others keep their value, so a file written by an older version, or by hand, never loses what it does not
/// say. Never throws away the whole file for one bad member.
[[nodiscard]] DisplaySettingsRead readDisplaySettings(const assets::JsonValue& object,
                                                      const DisplaySettings& base = {});

/// Saves `settings` to `file` (version kDisplaySettingsVersion).
[[nodiscard]] Result<void> saveDisplaySettings(const DisplaySettings& settings, const assets::SaveData& file);

/// Loads the settings from `file` over `base`. Nothing if there is no readable file of this version: a
/// missing file is the first run, a corrupt one is kept as `.bad` by SaveData and logged, and a file of
/// another version is ignored with a warning.
[[nodiscard]] std::optional<DisplaySettingsRead> loadDisplaySettings(const assets::SaveData& file,
                                                                     const DisplaySettings& base = {});

} // namespace teserra::engine
