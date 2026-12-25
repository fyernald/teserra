#pragma once

// The look of the editor in one place (docs/architecture/editor.md#the-look, ADR-0051): the window is a scene
// of the engine's UI, and every rect of it carries a UiStyle of one of the classes below, so its colors and
// text come from a UI theme (ADR-0044). The editor's own theme is built in (loadEditorTheme()); an editor
// that wants another look gives the window another theme, from a `.tuitheme` file that is reloaded while it
// runs. The sizes that the layout needs, which a theme does not hold, are EditorMetrics.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::assets {
class AssetRegistry;
} // namespace teserra::assets

namespace teserra::scene {
class UiTheme;
} // namespace teserra::scene

namespace teserra::editor {

/// Where the editor's built-in theme is kept: the dark gray look with an orange accent of the first design.
inline constexpr std::string_view kEditorThemePath = "editor://themes/dark.tuitheme";

/// The text of the editor's built-in theme, a `.tuitheme` kept at kEditorThemePath.
[[nodiscard]] std::string_view editorThemeText() noexcept;

/// The editor's built-in theme in `registry`, made from editorThemeText() the first time and shared at
/// kEditorThemePath after that, so a theme file that "extends" that path starts from it. Its sprites are the
/// white texture: make it with renderer::whiteTexture() first.
[[nodiscard]] assets::Asset<scene::UiTheme> loadEditorTheme(assets::AssetRegistry& registry);

/// The style classes of the editor's theme. A panel or a game's editor that adds a class of its own falls
/// back to the part before its last dot (UiStyle), so "editor.button.primary" looks like "editor.button"
/// until the theme names it.
namespace styles {
/// The whole window, behind everything.
inline constexpr std::string_view kWindow = "editor.window";
/// The menu bar along the top.
inline constexpr std::string_view kMenuBar = "editor.bar";
/// A title of the menu bar.
inline constexpr std::string_view kMenuTitle = "editor.menu";
/// The list a menu opens.
inline constexpr std::string_view kMenuList = "editor.popup";
/// An item of a menu.
inline constexpr std::string_view kMenuItem = "editor.menu.item";
/// A row of buttons under the menu bar.
inline constexpr std::string_view kToolbar = "editor.toolbar";
/// A button of a toolbar; on (a tool or a setting) while its action is checked.
inline constexpr std::string_view kToolButton = "editor.tool";
/// The status bar along the bottom.
inline constexpr std::string_view kStatusBar = "editor.bar.status";
/// The back of a panel.
inline constexpr std::string_view kPanel = "editor.panel";
/// The picture of the edited scene in the viewport: untinted, so the scene shows in its own colors.
inline constexpr std::string_view kView = "editor.view";
/// Text.
inline constexpr std::string_view kText = "editor.text";
/// Text that says less: a label of the inspector, a hint, a shortcut in a menu.
inline constexpr std::string_view kTextMuted = "editor.text.muted";
/// Text of a warning.
inline constexpr std::string_view kTextWarning = "editor.text.warning";
/// Text of an error.
inline constexpr std::string_view kTextError = "editor.text.error";
/// A button with a word on it.
inline constexpr std::string_view kButton = "editor.button";
/// The button a dialog wants pressed: Save.
inline constexpr std::string_view kButtonPrimary = "editor.button.primary";
/// A field typed into or dragged: names, numbers, paths.
inline constexpr std::string_view kField = "editor.field";
/// A box ticked on or off.
inline constexpr std::string_view kCheck = "editor.check";
/// A row of the outliner or of a list, on while it is selected.
inline constexpr std::string_view kRow = "editor.row";
/// The arrow of a row that opens and closes it.
inline constexpr std::string_view kArrow = "editor.arrow";
/// The header of a component in the inspector.
inline constexpr std::string_view kHeader = "editor.header";
/// The back of a dialog.
inline constexpr std::string_view kDialog = "editor.dialog";
} // namespace styles

/// The sizes of the editor's window, in UI units (which the App scales with the window and the player's UI
/// scale).
struct EditorMetrics {
    /// The height of text.
    f32 fontSize = 14.0F;
    /// The height of the menu bar.
    f32 menuBarHeight = 26.0F;
    /// The height of a toolbar.
    f32 toolbarHeight = 36.0F;
    /// The height of the status bar.
    f32 statusBarHeight = 24.0F;
    /// The height of a row of the outliner, the inspector, a menu or the console.
    f32 rowHeight = 24.0F;
    /// The space around the contents of a panel and between its rows.
    f32 padding = 6.0F;
    /// How far a child row of a tree is indented.
    f32 indent = 16.0F;
    /// The width of the labels of the inspector, as a part of its rows.
    f32 labelWidth = 0.4F;
    /// The width of a menu's list.
    f32 menuWidth = 240.0F;
};

/// What a button or a menu item shows besides its text: a short word until the theme has an icon font.
enum class Icon : u8 {
    None,
    NewFile,
    Open,
    Save,
    Undo,
    Redo,
    Select,
    Move,
    Rotate,
    Scale,
    Grid,
    Snap,
    Play,
    Pause,
    Step,
    Search,
    Add,
    Folder,
    Entity,
    Camera,
    Sprite,
    Tilemap,
    Light,
    Sound,
    Text,
    Prefab,
    Visible,
    Hidden,
    Warning,
    Error,
};

/// The text for `icon`: a few letters, or nothing for Icon::None.
[[nodiscard]] std::string_view iconText(Icon icon) noexcept;

} // namespace teserra::editor
