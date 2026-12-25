#pragma once

// The look of the editor in one place (docs/architecture/editor.md#the-look, #1022): its colors, sizes, fonts
// and icons. Every panel draws with these and with ImGui's style that applyTheme() fills from them, never
// with a color or a size of its own, so changing the look is changing a Theme.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <string>
#include <string_view>

struct ImGuiStyle;

namespace teserra::editor {

/// The colors of the editor, as sRGB values from 0 to 1, the way a picture of the design has them.
struct ThemeColors {
    /// Behind everything: the window, between the panels.
    Color window{};
    /// The inside of a panel.
    Color panel{};
    /// The title bars and tabs of panels, the menu bar and the toolbars.
    Color bar{};
    /// Fields, buttons and the rows of a list.
    Color frame{};
    /// A field, a button or a row under the mouse.
    Color frameHovered{};
    /// A field being typed in, a button held down.
    Color frameActive{};
    /// Lines between panels and around fields.
    Color border{};
    /// Text.
    Color text{};
    /// Labels, hints and the types in a list: text that matters less.
    Color textMuted{};
    /// The color of the editor: the selected tool, the selected row, the active tab, the Build button.
    Color accent{};
    /// The accent under the mouse.
    Color accentHovered{};
    /// Behind a selected row of a list, dimmer than the accent so its text stays readable.
    Color selection{};
    /// The X of a vector: also the color of the X axis in the viewport.
    Color axisX{};
    /// The Y of a vector and its axis.
    Color axisY{};
    /// The Z of a vector and its axis.
    Color axisZ{};
    /// Warnings in the console and the status bar.
    Color warning{};
    /// Errors.
    Color error{};
};

/// The sizes of the editor, in window units at a content scale of 1.
struct ThemeMetrics {
    /// The height of the font of text.
    f32 fontSize = 14.0F;
    /// The space between two widgets.
    Vec2 itemSpacing{8.0F, 6.0F};
    /// The space inside a field or a button, around its text.
    Vec2 framePadding{8.0F, 4.0F};
    /// The space inside a panel, around its contents.
    Vec2 panelPadding{8.0F, 8.0F};
    /// How round the corners of fields, buttons and panels are.
    f32 rounding = 3.0F;
    /// How far a child row of a tree is indented.
    f32 indent = 16.0F;
    /// The height of a toolbar.
    f32 toolbarHeight = 36.0F;
    /// The height of the status bar.
    f32 statusBarHeight = 24.0F;
    /// The width of the labels of the inspector, as a part of the panel's width.
    f32 labelWidth = 0.4F;
};

/// The editor's look: colors, sizes and the fonts it loads.
struct Theme {
    /// Its name, as a menu lists it.
    std::string name;
    /// The colors.
    ThemeColors colors{};
    /// The sizes.
    ThemeMetrics metrics{};
    /// The virtual path of the font of text (a TrueType file), as the App's mounts find it; empty uses
    /// ImGui's own. The editor program mounts its files as "editor://".
    std::string font{};
    /// The path of a font of icons that has the glyphs of Icon; empty draws icons as short words.
    std::string iconFont{};

    /// The dark gray look with an orange accent of the first design.
    [[nodiscard]] static Theme dark();
};

/// What a button or a menu item shows besides its text. A theme with an icon font draws a glyph; without one,
/// a short word or nothing.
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

/// The text for `icon` in a theme without an icon font: a few letters, or nothing for Icon::None.
[[nodiscard]] std::string_view iconText(Icon icon) noexcept;

/// Fills ImGui's style from the theme, at a content scale of `scale` (sizes and the font grow with it, as
/// ImGuiStyle::FontScaleDpi). Every color and size that ImGui draws with comes from the theme.
void applyTheme(const Theme& theme, ImGuiStyle& style, f32 scale = 1.0F);

} // namespace teserra::editor
