#pragma once

// Save data (docs/architecture/assets.md#save-data, #442): one JSON file of a game's progress or settings,
// read with defaults and written so that a crash never loses the previous file.
//
//   assets::SaveData save{app.mounts(), "user://progress.json"};
//   assets::SaveLoad loaded = save.load();
//   if (loaded.status == assets::SaveStatus::Loaded) {
//       const i64 embers = loaded.document->root()["embers"].asInt().value_or(0);
//   }                                          // Missing or Corrupt: use the defaults
//   (void)save.save(1, [&](assets::JsonWriter& json) { json.key("embers").integer(embers); });

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace teserra::assets {

/// What SaveData::load() found.
enum class SaveStatus : u8 {
    /// A readable file with a version: `SaveLoad::document` holds it.
    Loaded,
    /// There is no file yet (a first run).
    Missing,
    /// The file could not be read or is not a JSON object with an integer "version". It was kept as
    /// `<path>.bad` when it could be read, and a warning was logged.
    Corrupt,
};

/// The result of SaveData::load(): it never fails, so a game starts with its defaults whatever the disk
/// holds.
struct SaveLoad {
    /// Whether the file was there, was read or was corrupt.
    SaveStatus status = SaveStatus::Missing;
    /// The parsed file, for SaveStatus::Loaded only. Its root is an object.
    std::optional<JsonDocument> document{};
    /// The "version" the file was saved with, for SaveStatus::Loaded only, so a game can migrate older files.
    i64 version = 0;
};

/// A save file at a virtual path (usually on the "user" mount, AppConfig::userDataName). The file is a JSON
/// object whose first member is "version", which the game bumps when its layout changes and uses to migrate
/// older files. Cheap to create: it holds the path and reads nothing until load(). The MountTable must
/// outlive it.
class SaveData {
public:
    /// A save file at the virtual `path`, on the mount points `mounts`, which must outlive this object.
    SaveData(const MountTable& mounts, std::string path)
        : m_mounts(&mounts), m_path(std::move(path)) {}

    /// Reads the file. A missing file is SaveStatus::Missing. A file that cannot be parsed or has no integer
    /// "version" is SaveStatus::Corrupt: a warning is logged and its bytes are written to `<path>.bad`
    /// (replacing an older one), so the player's data can be recovered by hand, and the next save() replaces
    /// the file. Never fails and never changes the file itself.
    [[nodiscard]] SaveLoad load() const;

    /// Replaces the file with a JSON object with "version" `version` and the members that `write` adds:
    /// `write` calls `json.key(...)` and a value for each member. The bytes go to `<path>.tmp` first, and
    /// only then replace the file (FileSystem::writeFile()), so a crash while writing leaves the previous
    /// file. Errors: those of MountTable::writeFile(), such as NotFound when the mount's directory does not
    /// exist.
    [[nodiscard]] Result<void> save(i64 version, const std::function<void(JsonWriter&)>& write) const;

    /// The virtual path of the save file.
    [[nodiscard]] const std::string& path() const noexcept { return m_path; }

private:
    const MountTable* m_mounts;
    std::string m_path;
};

} // namespace teserra::assets
