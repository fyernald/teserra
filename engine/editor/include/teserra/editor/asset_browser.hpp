#pragma once

// The files of a project as the editor's Assets panel shows them (docs/architecture/editor.md#assets, #1023):
// the folders and files under a mount of the asset registry ("assets://"), what kind of asset each file is,
// a search and a filter by kind, and whether the folder changed on disk since it was read, so that new and
// changed files show at once. Headless, like the document: the panel draws it, and tests use it alone.
//
//   AssetBrowser browser(fileSystem, "/project/assets", "assets");
//   browser.enter("levels");                       // assets://levels
//   for (const AssetEntry& entry : browser.entries()) { ... entry.path is "assets://levels/cave.tscene" }
//   if (browser.refresh()) { draw it again }       // a few times a second

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/file_system.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::editor {

/// What a file of the project is, from its extension.
enum class AssetKind : u8 {
    /// A folder.
    Folder,
    /// A picture a sprite can show (.png) or a sheet of them (.tsheet, .tatlas, .aseprite).
    Picture,
    /// A prefab (.tprefab): entities to place.
    Prefab,
    /// A scene (.tscene).
    Scene,
    /// A sound (.wav, .ogg, .mp3, .flac).
    Sound,
    /// A font (.tfont, .fnt, .ttf, .otf).
    Font,
    /// An animation, a state machine or an animator (.tanim, .tclip, .tfsm, .tanimator).
    Animation,
    /// A tileset or a map (.tsj, .tmj, .tmx, .tsx).
    Tilemap,
    /// Any other file.
    Other,
};

/// The kind of the file named `name`, by its extension, case-insensitively.
[[nodiscard]] AssetKind assetKind(std::string_view name) noexcept;
/// "Pictures": the kind's name, as the panel's filter shows it.
[[nodiscard]] std::string_view assetKindName(AssetKind kind) noexcept;

/// A folder or file of the folder shown.
struct AssetEntry {
    /// Its name, with its extension.
    std::string name;
    /// Its virtual path, such as "assets://levels/cave.tscene", for the asset registry.
    std::string path;
    /// What it is.
    AssetKind kind = AssetKind::Other;
    /// When a file was last written and its size; zero for a folder.
    platform::FileStamp stamp{};
};

/// Whether `entry` shows with the search text `search` (in its name, case-insensitively; empty shows all)
/// and the filter `kind` (null shows every kind; a folder always shows, so that one can go into it).
[[nodiscard]] bool assetShows(const AssetEntry& entry, std::string_view search,
                              const AssetKind* kind) noexcept;

/// A folder of a mount and its entries.
class AssetBrowser {
public:
    /// Shows the files under `directory` of `fileSystem` (which must outlive it) as the virtual paths
    /// "<scheme>://...", starting at its top folder. Nothing is read until open(), enter() or refresh().
    AssetBrowser(platform::FileSystem& fileSystem, std::string directory, std::string scheme = "assets");

    /// Shows `folder`, a path below the top folder with '/' ("" for the top one). Errors: those of
    /// FileSystem::listDirectory(), with the shown folder left as it was.
    Result<void> open(std::string_view folder);
    /// Goes into the folder `name` of the shown one.
    Result<void> enter(std::string_view name);
    /// Goes to the folder above, if the shown one is not the top folder.
    Result<void> up();
    /// Reads the shown folder again; whether anything in it changed: a file added, removed or written, as
    /// asset hot reload sees it. A folder that is gone shows the top folder again.
    Result<bool> refresh();

    /// The shown folder below the top one, with '/'; "" for the top folder.
    [[nodiscard]] const std::string& folder() const noexcept { return m_folder; }
    /// The shown folder as a virtual path: "assets://levels".
    [[nodiscard]] std::string folderPath() const;
    /// The folders and files of the shown folder, folders first, by name.
    [[nodiscard]] const std::vector<AssetEntry>& entries() const noexcept { return m_entries; }
    /// The directory of the file system that the top folder is.
    [[nodiscard]] const std::string& directory() const noexcept { return m_directory; }

private:
    [[nodiscard]] Result<std::vector<AssetEntry>> read(std::string_view folder) const;

    platform::FileSystem* m_fileSystem;
    std::string m_directory;
    std::string m_scheme;
    std::string m_folder;
    std::vector<AssetEntry> m_entries;
};

} // namespace teserra::editor
