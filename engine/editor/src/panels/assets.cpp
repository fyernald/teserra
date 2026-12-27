#include <teserra/editor/panels/assets.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/platform.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

namespace teserra::editor {

namespace {

// The icon of a tile without a preview.
Icon kindIcon(AssetKind kind) noexcept {
    switch (kind) {
        case AssetKind::Folder:
            return Icon::Folder;
        case AssetKind::Picture:
            return Icon::Sprite;
        case AssetKind::Prefab:
            return Icon::Prefab;
        case AssetKind::Scene:
            return Icon::Scene;
        case AssetKind::Sound:
            return Icon::Sound;
        case AssetKind::Font:
            return Icon::Text;
        case AssetKind::Animation:
            return Icon::Animation;
        case AssetKind::Tilemap:
            return Icon::Tilemap;
        case AssetKind::Other:
            return Icon::File;
    }
    return Icon::File;
}

// The kinds the filter offers, after All.
constexpr std::array kFilterKinds{AssetKind::Picture, AssetKind::Prefab, AssetKind::Scene, AssetKind::Sound,
                                  AssetKind::Animation};

// Whether a picture asset can be shown as a texture of its own.
bool hasPreview(const AssetEntry& entry) noexcept {
    return entry.kind == AssetKind::Picture && (entry.name.ends_with(".png") || entry.name.ends_with(".PNG"));
}

} // namespace

AssetsPanel::AssetsPanel(AssetBrowser browser, assets::AssetRegistry* registry)
    : m_browser(std::move(browser)), m_registry(registry) {
}

void AssetsPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = metrics.padding;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const ecs::Entity top = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kPanel, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    m_up = ui.iconButton(top, Icon::Up, "Up a folder");
    m_path = ui.text(top, std::string(), styles::kTextMuted, {200.0F, 0.0F});
    m_search = ui.textField(top, std::string(), "Search the folder");
    const auto filter = [&](std::string label, std::optional<AssetKind> kind) {
        const ecs::Entity button = ui.button(top, std::move(label), styles::kToolButton, {74.0F, 0.0F});
        window.add<scene::UiToggle>(button, scene::UiToggle{.on = !kind});
        m_filters.push_back({.button = button, .kind = kind});
    };
    filter("All", std::nullopt);
    for (const AssetKind kind : kFilterKinds) {
        filter(std::string(assetKindName(kind)), kind);
    }
    const ecs::Entity list = ui.scrolling(root, styles::kPanel);
    m_grid = ui.box(list, Vec2{0.0F}, styles::kPanel);
    window.add<scene::UiContainer>(m_grid, scene::UiContainer{.kind = scene::UiLayoutKind::Grid,
                                                              .spacing = 4.0F,
                                                              .cross = scene::UiAlign::Start,
                                                              .columns = 1,
                                                              .fitHeight = true});
    m_more = ui.text(list, std::string(), styles::kTextMuted, {0.0F, metrics.rowHeight});
    // What follows the mouse while a tile is dragged: its icon and its name.
    m_ghost = ui.rect(ecs::Entity{}, scene::UiRect{.size = {kTileWidth, metrics.rowHeight}}, styles::kStats);
    scene::UiRect& ghost = world.get<scene::UiRect>(m_ghost);
    ghost.layer = UiBuilder::kPopupLayer;
    ghost.visible = false;
    m_ghostName = ui.text(m_ghost, std::string(), styles::kText);
    world.get<scene::UiRect>(m_ghostName) = scene::UiRect::filled(4.0F);
    if (!world.hasResource<AssetDrag>()) {
        world.insertResource<AssetDrag>(AssetDrag{});
    }
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_dragCursor = world.resource<ecs::Events<scene::UiDragStarted>>().latest();
}

void AssetsPanel::connect(EditorContext& context) {
    if (m_browser || context.app == nullptr) {
        return;
    }
    engine::App& app = *context.app;
    const std::optional<std::string_view> directory = app.mounts().directory("assets");
    if (!directory) {
        return;
    }
    m_registry = &app.assets();
    m_browser.emplace(app.platform().fileSystem(), std::string(*directory), "assets");
    m_dirty = true;
}

void AssetsPanel::makeTile(EditorContext& context) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    Tile tile;
    tile.entity = ui.box(m_grid, {kTileWidth, kTileHeight}, styles::kRow);
    window.add<scene::UiButton>(tile.entity);
    window.add<scene::UiToggle>(tile.entity);
    window.add<scene::UiDraggable>(tile.entity,
                                   scene::UiDraggable{.kinds = kAssetDragKind, .ghost = m_ghost});
    constexpr f32 kPicture = 56.0F;
    tile.preview = ui.rect(tile.entity, scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -6.0F}, Vec2{kPicture}),
                           styles::kView);
    tile.icon = ui.icon(tile.entity, Icon::File, styles::kIconMuted, Vec2{kPicture});
    world.get<scene::UiRect>(tile.icon) =
        scene::UiRect::anchored({0.5F, 1.0F}, {0.0F, -6.0F}, Vec2{kPicture});
    world.get<scene::Text>(tile.icon).size = 36.0F;
    tile.name = ui.text(tile.entity, std::string(), styles::kText, {kTileWidth - 6.0F, 20.0F}, true);
    world.get<scene::UiRect>(tile.name) =
        scene::UiRect::anchored({0.5F, 0.0F}, {0.0F, 4.0F}, {kTileWidth - 6.0F, 20.0F});
    window.add<scene::UiTextFit>(tile.name);
    m_tiles.push_back(tile);
}

void AssetsPanel::showEntries(EditorContext& context) {
    m_dirty = false;
    if (!m_browser.has_value()) {
        return;
    }
    const AssetBrowser& browser = *m_browser;
    ecs::World& world = context.ui.scene().world();
    const std::vector<AssetEntry>& entries = browser.entries();
    const AssetKind* kind = m_kind.has_value() ? &m_kind.value() : nullptr;
    usize matching = 0;
    m_shown = 0;
    for (usize index = 0; index < entries.size(); ++index) {
        const AssetEntry& entry = entries[index];
        if (!assetShows(entry, m_shownSearch, kind)) {
            continue;
        }
        ++matching;
        if (m_shown >= kMaxTiles) {
            continue;
        }
        if (m_shown == m_tiles.size()) {
            makeTile(context);
        }
        Tile& tile = m_tiles[m_shown++];
        tile.entry = index;
        world.get<scene::UiRect>(tile.entity).visible = true;
        world.get<scene::UiToggle>(tile.entity).on = false;
        context.ui.setText(tile.name, entry.name);
        const bool preview = m_registry != nullptr && hasPreview(entry);
        scene::SpriteRenderer& picture = world.get<scene::SpriteRenderer>(tile.preview);
        if (preview) {
            if (picture.texture.isNull() || m_registry->path(picture.texture.id()) != entry.path) {
                picture.texture = m_registry->loadAsync<renderer::Texture>(entry.path);
            }
        } else {
            picture.texture = {};
        }
        world.get<scene::UiRect>(tile.preview).visible = preview;
        world.get<scene::UiRect>(tile.icon).visible = !preview;
        context.ui.setText(tile.icon, std::string(iconText(kindIcon(entry.kind))));
    }
    for (usize index = m_shown; index < m_tiles.size(); ++index) {
        world.get<scene::UiRect>(m_tiles[index].entity).visible = false;
        world.get<scene::SpriteRenderer>(m_tiles[index].preview).texture = {};
    }
    context.ui.setText(m_path, browser.folderPath());
    context.ui.setText(m_more, matching > m_shown
                                   ? std::format("{} more. Search to find them.", matching - m_shown)
                               : entries.empty() ? std::string("This folder is empty.")
                               : matching == 0   ? std::string("Nothing here matches.")
                                                 : std::string());
}

void AssetsPanel::handleClicks(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        if (click.entity == m_up) {
            if (const Result<void> went = m_browser->up(); !went) {
                TESERRA_LOG_WARN(LogCategory::App, "The folder above cannot be shown: {}", went.error());
            }
            m_dirty = true;
            return;
        }
        if (const auto filter = std::ranges::find(m_filters, click.entity, &Filter::button);
            filter != m_filters.end()) {
            m_kind = filter->kind;
            for (const Filter& each : m_filters) {
                world.get<scene::UiToggle>(each.button).on = each.kind == m_kind;
            }
            m_dirty = true;
            return;
        }
        const auto tile =
            std::ranges::find(m_tiles.begin(), m_tiles.begin() + static_cast<std::ptrdiff_t>(m_shown),
                              click.entity, &Tile::entity);
        if (tile == m_tiles.begin() + static_cast<std::ptrdiff_t>(m_shown)) {
            return;
        }
        const AssetEntry& entry = m_browser->entries()[tile->entry];
        if (click.count >= 2 && entry.kind == AssetKind::Folder) {
            const std::string name = entry.name; // the entries change
            if (const Result<void> went = m_browser->enter(name); !went) {
                TESERRA_LOG_WARN(LogCategory::App, "The folder '{}' cannot be shown: {}", name, went.error());
            }
            m_dirty = true;
            return;
        }
        for (usize index = 0; index < m_shown; ++index) {
            world.get<scene::UiToggle>(m_tiles[index].entity).on = m_tiles[index].entity == click.entity;
        }
    });
}

void AssetsPanel::update(EditorContext& context) {
    connect(context);
    ecs::World& world = context.ui.scene().world();
    if (!m_browser) {
        context.ui.setText(m_more, "No folder of assets is mounted.");
        return;
    }
    // Read at first, and then every few frames, so that files changed on disk show.
    if (m_age++ % kRefreshFrames == 0) {
        if (const Result<bool> changed = m_browser->refresh(); changed) {
            m_dirty = m_dirty || *changed;
        } else if (m_age == 1) {
            TESERRA_LOG_WARN(LogCategory::App, "The assets cannot be shown: {}", changed.error());
        }
    }
    handleClicks(context);
    if (const std::string& typed = world.get<scene::UiTextInput>(m_search).text; typed != m_shownSearch) {
        m_shownSearch = typed;
        m_dirty = true;
    }
    // As many columns as the panel's width holds.
    if (const scene::UiResolved* grid = world.tryGet<scene::UiResolved>(m_grid)) {
        const auto columns =
            static_cast<u32>(std::max(1.0F, std::floor((grid->rect.size.x + 4.0F) / (kTileWidth + 4.0F))));
        if (columns != m_columns) {
            m_columns = columns;
            world.get<scene::UiContainer>(m_grid).columns = columns;
        }
    }
    // A tile picked up: what the viewport and the inspector take when it is dropped on them.
    world.resource<ecs::Events<scene::UiDragStarted>>().read(
        m_dragCursor, [&](const scene::UiDragStarted& drag) {
            const auto tile = std::ranges::find(m_tiles, drag.entity, &Tile::entity);
            if (tile == m_tiles.end()) {
                return;
            }
            const AssetEntry& entry = m_browser->entries()[tile->entry];
            world.resource<AssetDrag>() =
                AssetDrag{.tile = drag.entity, .path = entry.path, .kind = entry.kind};
            context.ui.setText(m_ghostName, entry.name);
        });
    if (m_dirty) {
        showEntries(context);
    }
}

const AssetsPanel::Tile* AssetsPanel::tileOf(std::string_view name) const noexcept {
    if (!m_browser) {
        return nullptr;
    }
    for (usize index = 0; index < m_shown; ++index) {
        if (m_browser->entries()[m_tiles[index].entry].name == name) {
            return &m_tiles[index];
        }
    }
    return nullptr;
}

ecs::Entity AssetsPanel::filterButton(std::optional<AssetKind> kind) const noexcept {
    const auto found = std::ranges::find(m_filters, kind, &Filter::kind);
    return found != m_filters.end() ? found->button : ecs::Entity{};
}

} // namespace teserra::editor
