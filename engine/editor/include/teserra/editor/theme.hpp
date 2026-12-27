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

namespace teserra::rhi {
class Device;
} // namespace teserra::rhi

namespace teserra::renderer {
class Font;
class Texture;
} // namespace teserra::renderer

namespace teserra::scene {
class UiTheme;
} // namespace teserra::scene

namespace teserra::editor {

/// Where the editor's built-in theme is kept: the dark gray look with an orange accent of the first design.
inline constexpr std::string_view kEditorThemePath = "editor://themes/dark.tuitheme";

/// The text of the editor's built-in theme, a `.tuitheme` kept at kEditorThemePath.
[[nodiscard]] std::string_view editorThemeText() noexcept;

/// The editor's built-in theme in `registry`, made from editorThemeText() the first time and shared at
/// kEditorThemePath after that, so a theme file that "extends" that path starts from it. Its fonts and
/// pictures are those of loadEditorAssets(): call that first.
[[nodiscard]] assets::Asset<scene::UiTheme> loadEditorTheme(assets::AssetRegistry& registry);

/// Where the editor's text font is kept: Roboto, built into the editor.
inline constexpr std::string_view kEditorFontPath = "editor://fonts/roboto.tfont";
/// Where the editor's icon font is kept: the icons of Lucide, by iconText().
inline constexpr std::string_view kEditorIconFontPath = "editor://fonts/icons.tfont";
/// Where the editor's rounded rectangle is kept: white, with rounded corners, nine-sliced by the theme.
inline constexpr std::string_view kRoundedTexturePath = "editor://textures/rounded";
/// The outline of that rectangle, two texels wide: a frame drawn around something.
inline constexpr std::string_view kFrameTexturePath = "editor://textures/frame";

/// The fonts and pictures the editor's theme draws with, made on the device.
struct EditorAssets {
    /// The engine's white texture (renderer::whiteTexture()): the picture of a plain rect.
    assets::Asset<renderer::Texture> white{};
    /// A white rectangle with rounded corners, at kRoundedTexturePath.
    assets::Asset<renderer::Texture> rounded{};
    /// Its outline, at kFrameTexturePath.
    assets::Asset<renderer::Texture> frame{};
    /// The text font, at kEditorFontPath.
    assets::Asset<renderer::Font> font{};
    /// The icon font, at kEditorIconFontPath.
    assets::Asset<renderer::Font> icons{};
};

/// Makes the editor's fonts and pictures in `registry`, once, at the paths above, so that its theme finds
/// them: call it before loadEditorTheme(). The fonts are compiled into the editor; nothing is read from disk.
[[nodiscard]] EditorAssets loadEditorAssets(assets::AssetRegistry& registry, rhi::Device& device);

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
/// The label of a toolbar button, dimmed with it when it cannot run.
inline constexpr std::string_view kToolLabel = "editor.label.tool";
/// The frame around the viewport while the game plays.
inline constexpr std::string_view kPlayingFrame = "editor.playing";
/// The bar over the viewport that says the game plays.
inline constexpr std::string_view kPlayingBar = "editor.playing.bar";
/// The words on that bar.
inline constexpr std::string_view kPlayingText = "editor.text.playing";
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
/// A text in the accent color: the title of a component.
inline constexpr std::string_view kTextAccent = "editor.text.accent";
/// Text of a warning.
inline constexpr std::string_view kTextWarning = "editor.text.warning";
/// Text of an error.
inline constexpr std::string_view kTextError = "editor.text.error";
/// An icon (iconText()), in the icon font.
inline constexpr std::string_view kIcon = "editor.icon";
/// An icon that says less: the kind of a row, a hint.
inline constexpr std::string_view kIconMuted = "editor.icon.muted";
/// An icon in the accent color: the kind of a component in its header.
inline constexpr std::string_view kIconAccent = "editor.icon.accent";
/// A button with a word on it.
inline constexpr std::string_view kButton = "editor.button";
/// A button with an icon on it: an editor.button in the icon font.
inline constexpr std::string_view kIconButton = "editor.button.icon";
/// The button a dialog wants pressed: Save.
inline constexpr std::string_view kButtonPrimary = "editor.button.primary";
/// A field typed into or dragged: names, numbers, paths.
inline constexpr std::string_view kField = "editor.field";
/// A box ticked on or off.
inline constexpr std::string_view kCheck = "editor.check";
/// The tag of an axis of a vector in the inspector, in the axis's color: X red, Y green, Z blue, W gray.
inline constexpr std::string_view kAxisX = "editor.axis.x";
/// The tag of the Y axis.
inline constexpr std::string_view kAxisY = "editor.axis.y";
/// The tag of the Z axis.
inline constexpr std::string_view kAxisZ = "editor.axis.z";
/// The tag of the W part of a four-part vector.
inline constexpr std::string_view kAxisW = "editor.axis.w";
/// The style of the tag of axis `axis` (0 is X).
[[nodiscard]] constexpr std::string_view axisStyle(usize axis) noexcept {
    switch (axis) {
        case 0:
            return kAxisX;
        case 1:
            return kAxisY;
        case 2:
            return kAxisZ;
        default:
            return kAxisW;
    }
}
/// The box of the numbers of the last frame over the viewport's picture.
inline constexpr std::string_view kStats = "editor.stats";
/// The filled part of a bar that shows a share, such as a part of the frame in the profiler.
inline constexpr std::string_view kMeter = "editor.meter";
/// The whole length of such a bar, behind its filled part.
inline constexpr std::string_view kMeterTrack = "editor.meter.track";
/// A color field's patch of its color: the field sets the tint, the theme only the shape.
inline constexpr std::string_view kSwatch = "editor.swatch";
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
    /// The height of an icon.
    f32 iconSize = 18.0F;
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

/// A picture of the editor's icon font (Lucide), drawn in styles::kIcon or on a styles::kIconButton.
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
    Particles,
    Interface,
    Body,
    Collider,
    Component,
    Visible,
    Hidden,
    Warning,
    Error,
    Close,
    Collapsed,
    Expanded,
    Layout,
    Check,
    Stop,
    Slower,
    Faster,
    Focus,
    Scene,
    Animation,
    File,
    Up,
};

/// The glyph of `icon` in the icon font, as UTF-8; empty for Icon::None.
[[nodiscard]] std::string_view iconText(Icon icon) noexcept;
/// The codepoint of `icon` in the icon font (a character of the Private Use Area); 0 for Icon::None.
[[nodiscard]] char32_t iconCodepoint(Icon icon) noexcept;

} // namespace teserra::editor
