#pragma once

// The asset browser of the editor (docs/architecture/editor.md#assets, #1023): the folders and files of the
// project (the "assets" mount of the App, or one given), as tiles with a preview of each picture and the icon
// of each other kind, a search, a filter by kind, and the way into a folder and back up. New and changed
// files show within half a second. A tile is dragged into the viewport to place a sprite or a prefab, or onto
// an asset field of the inspector to set it; the drag is the window's AssetDrag resource while it lasts.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/asset_browser.hpp>
#include <teserra/editor/panel.hpp>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {
class AssetRegistry;
} // namespace teserra::assets

namespace teserra::editor {

/// The UiDraggable kind of an asset's tile, which the viewport and the inspector's asset fields take.
inline constexpr u32 kAssetDragKind = 1U << 8U;

/// What is dragged out of the asset browser: a resource of the window's scene, set when a tile is picked up.
struct AssetDrag {
    /// The tile that is dragged; null when none was.
    ecs::Entity tile{};
    /// The asset's virtual path.
    std::string path;
    /// What it is.
    AssetKind kind = AssetKind::Other;
};

/// The assets panel.
class AssetsPanel final : public Panel {
public:
    /// Tiles shown at most: the rest of a large folder is found with the search.
    static constexpr usize kMaxTiles = 240;
    /// The frames between two reads of the folder, for files changed on disk.
    static constexpr u32 kRefreshFrames = 30;
    /// The size of a tile.
    static constexpr f32 kTileWidth = 88.0F;
    /// The height of a tile, its picture and its name.
    static constexpr f32 kTileHeight = 92.0F;

    /// A tile of the grid.
    struct Tile {
        /// The tile: a button that is dragged.
        ecs::Entity entity{};
        /// The picture of a picture asset, with its texture loaded in the background.
        ecs::Entity preview{};
        /// The icon of the other kinds.
        ecs::Entity icon{};
        /// The file's name.
        ecs::Entity name{};
        /// The entry of AssetBrowser::entries() it shows.
        usize entry = 0;
    };

    /// The files of the App's "assets" mount, read through its file system, with previews from its assets.
    AssetsPanel() = default;
    /// The files of `browser`, with previews loaded through `registry` (null for none): for tests and tools.
    AssetsPanel(AssetBrowser browser, assets::AssetRegistry* registry);

    [[nodiscard]] std::string_view title() const noexcept override { return "Assets"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The folders and files, once there are some.
    [[nodiscard]] const AssetBrowser* browser() const noexcept { return m_browser ? &*m_browser : nullptr; }
    /// The tiles, the first ones shown in the order of the browser's entries that pass the search and the
    /// filter.
    [[nodiscard]] const std::vector<Tile>& tiles() const noexcept { return m_tiles; }
    /// How many tiles show.
    [[nodiscard]] usize shownTiles() const noexcept { return m_shown; }
    /// The tile of the entry named `name`, if it shows.
    [[nodiscard]] const Tile* tileOf(std::string_view name) const noexcept;
    /// The search field.
    [[nodiscard]] ecs::Entity searchField() const noexcept { return m_search; }
    /// The button that goes up a folder.
    [[nodiscard]] ecs::Entity upButton() const noexcept { return m_up; }
    /// The button of the filter `kind`, or of every kind (nullopt).
    [[nodiscard]] ecs::Entity filterButton(std::optional<AssetKind> kind) const noexcept;
    /// The words under the tiles: how many more files there are than show, or that the folder is empty.
    [[nodiscard]] ecs::Entity moreText() const noexcept { return m_more; }

private:
    struct Filter {
        ecs::Entity button{};
        std::optional<AssetKind> kind;
    };

    // Finds the App's mount the first time, and shows its top folder.
    void connect(EditorContext& context);
    // Builds the tiles of what passes the search and the filter.
    void showEntries(EditorContext& context);
    void makeTile(EditorContext& context);
    void handleClicks(EditorContext& context);

    std::optional<AssetBrowser> m_browser;
    assets::AssetRegistry* m_registry = nullptr;
    ecs::Entity m_up{};
    ecs::Entity m_path{};
    ecs::Entity m_search{};
    ecs::Entity m_grid{};
    ecs::Entity m_more{};
    ecs::Entity m_ghost{};
    ecs::Entity m_ghostName{};
    std::vector<Filter> m_filters;
    std::vector<Tile> m_tiles;
    usize m_shown = 0;
    std::optional<AssetKind> m_kind;
    std::string m_shownSearch;
    u32 m_age = 0;
    u32 m_columns = 0;
    bool m_dirty = true;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_dragCursor;
};

} // namespace teserra::editor
