#pragma once

// Saved input bindings (docs/architecture/platform-abstraction.md#input-actions, #621): the sources of a
// game's input actions as JSON, so the player's rebinds survive a restart. The game defines its actions with
// their default sources in code; the file only says what the player changed.
//
//   engine::loadInputBindings(app.actions(), assets::SaveData{app.mounts(), "user://input.json"});
//   ...                                     // the rebind screen calls actions.clear() and actions.bind()
//   (void)engine::saveInputBindings(app.actions(), assets::SaveData{app.mounts(), "user://input.json"});

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/assets/save_data.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/input_actions.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace teserra::engine {

/// The version of the bindings file; saved in its "version" member.
inline constexpr i64 kInputBindingsVersion = 1;

/// `source` as text: "Key:Space", "Mouse:Left", "Gamepad:South" or "Axis:LeftX-" (an axis half, with the
/// direction), the names of platform::keyName(), mouseButtonName(), gamepadButtonName() and
/// gamepadAxisName().
[[nodiscard]] std::string sourceToText(const platform::ActionSource& source);
/// The source `text` names, or nothing if it is not written as sourceToText() writes it.
[[nodiscard]] std::optional<platform::ActionSource> sourceFromText(std::string_view text);

/// Writes the "actions" member of the bindings file: for each action of `actions`, its sources by kind.
void writeInputBindings(const platform::InputActions& actions, assets::JsonWriter& json);

/// What readInputBindings() did.
struct InputBindingsReport {
    /// Actions whose sources were replaced.
    u32 applied = 0;
    /// Entries that were left out: an action the game no longer has, one of another kind, an unreadable
    /// source.
    u32 skipped = 0;
};

/// Reads the "actions" member (an object) of a bindings file into `actions`. An action named there gets
/// exactly the sources written, replacing its defaults, if the entry reads completely; an action the file
/// does not name keeps its defaults, and an entry that does not read (unknown action, other kind, bad source)
/// is skipped and counted, never half applied.
InputBindingsReport readInputBindings(platform::InputActions& actions,
                                      const assets::JsonValue& actionsMember);

/// Saves the bindings to `file` (version kInputBindingsVersion).
[[nodiscard]] Result<void> saveInputBindings(const platform::InputActions& actions,
                                             const assets::SaveData& file);
/// Loads the bindings from `file` if there is a readable one; a missing or corrupt file leaves the defaults
/// (SaveData logs the corrupt one and keeps it as `.bad`). A file of another version is ignored with a
/// warning.
InputBindingsReport loadInputBindings(platform::InputActions& actions, const assets::SaveData& file);

} // namespace teserra::engine
