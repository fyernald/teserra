#include <teserra/editor/theme.hpp>

#include <imgui.h>

#include <cmath>

namespace teserra::editor {

namespace {

// 0xRRGGBB as a color.
constexpr Color rgb(u32 hex, f32 alpha = 1.0F) noexcept {
    return Color{.r = static_cast<f32>((hex >> 16U) & 0xFFU) / 255.0F,
                 .g = static_cast<f32>((hex >> 8U) & 0xFFU) / 255.0F,
                 .b = static_cast<f32>(hex & 0xFFU) / 255.0F,
                 .a = alpha};
}

ImVec4 imgui(Color color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

Color withAlpha(Color color, f32 alpha) noexcept {
    color.a = alpha;
    return color;
}

ImVec2 scaled(Vec2 size, f32 scale) noexcept {
    return {std::round(size.x * scale), std::round(size.y * scale)};
}

} // namespace

Theme Theme::dark() {
    Theme theme;
    theme.name = "Dark";
    theme.colors = ThemeColors{
        .window = rgb(0x1B1B1D),
        .panel = rgb(0x232326),
        .bar = rgb(0x2A2A2D),
        .frame = rgb(0x333337),
        .frameHovered = rgb(0x3D3D42),
        .frameActive = rgb(0x47474D),
        .border = rgb(0x131315),
        .text = rgb(0xE2E2E4),
        .textMuted = rgb(0x8E8E94),
        .accent = rgb(0xF2921D),
        .accentHovered = rgb(0xFFA940),
        .selection = rgb(0x8A5216),
        .axisX = rgb(0xE5483C),
        .axisY = rgb(0x52BF59),
        .axisZ = rgb(0x4381E5),
        .warning = rgb(0xE8B52A),
        .error = rgb(0xE5484D),
    };
    theme.font = "editor://fonts/AtkinsonHyperlegible-Regular.ttf";
    return theme;
}

std::string_view iconText(Icon icon) noexcept {
    switch (icon) {
        case Icon::None:
            return "";
        case Icon::NewFile:
            return "New";
        case Icon::Open:
            return "Open";
        case Icon::Save:
            return "Save";
        case Icon::Undo:
            return "Undo";
        case Icon::Redo:
            return "Redo";
        case Icon::Select:
            return "Select";
        case Icon::Move:
            return "Move";
        case Icon::Rotate:
            return "Rotate";
        case Icon::Scale:
            return "Scale";
        case Icon::Grid:
            return "Grid";
        case Icon::Snap:
            return "Snap";
        case Icon::Play:
            return "Play";
        case Icon::Pause:
            return "Pause";
        case Icon::Step:
            return "Step";
        case Icon::Search:
            return "Search";
        case Icon::Add:
            return "+";
        case Icon::Folder:
            return "Folder";
        case Icon::Entity:
            return "Entity";
        case Icon::Camera:
            return "Camera";
        case Icon::Sprite:
            return "Sprite";
        case Icon::Tilemap:
            return "Tilemap";
        case Icon::Light:
            return "Light";
        case Icon::Sound:
            return "Sound";
        case Icon::Text:
            return "Text";
        case Icon::Prefab:
            return "Prefab";
        case Icon::Visible:
            return "o";
        case Icon::Hidden:
            return "-";
        case Icon::Warning:
            return "!";
        case Icon::Error:
            return "x";
    }
    return "";
}

void applyTheme(const Theme& theme, ImGuiStyle& style, f32 scale) {
    const ThemeColors& c = theme.colors;
    const ThemeMetrics& m = theme.metrics;
    style = ImGuiStyle();
    style.FontSizeBase = m.fontSize;
    style.FontScaleDpi = scale;
    style.WindowPadding = scaled(m.panelPadding, scale);
    style.FramePadding = scaled(m.framePadding, scale);
    style.ItemSpacing = scaled(m.itemSpacing, scale);
    style.ItemInnerSpacing = scaled(m.itemSpacing * 0.5F, scale);
    style.IndentSpacing = std::round(m.indent * scale);
    style.WindowRounding = 0.0F; // docked panels meet edge to edge
    style.ChildRounding = m.rounding * scale;
    style.FrameRounding = m.rounding * scale;
    style.PopupRounding = m.rounding * scale;
    style.GrabRounding = m.rounding * scale;
    style.TabRounding = m.rounding * scale;
    style.ScrollbarRounding = m.rounding * scale;
    style.WindowBorderSize = 1.0F;
    style.FrameBorderSize = 0.0F;
    style.TabBorderSize = 0.0F;
    style.WindowMenuButtonPosition = ImGuiDir_None;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = imgui(c.text);
    colors[ImGuiCol_TextDisabled] = imgui(c.textMuted);
    colors[ImGuiCol_WindowBg] = imgui(c.panel);
    colors[ImGuiCol_ChildBg] = imgui(withAlpha(c.panel, 0.0F));
    colors[ImGuiCol_PopupBg] = imgui(c.bar);
    colors[ImGuiCol_Border] = imgui(c.border);
    colors[ImGuiCol_BorderShadow] = imgui(withAlpha(c.border, 0.0F));
    colors[ImGuiCol_FrameBg] = imgui(c.frame);
    colors[ImGuiCol_FrameBgHovered] = imgui(c.frameHovered);
    colors[ImGuiCol_FrameBgActive] = imgui(c.frameActive);
    colors[ImGuiCol_TitleBg] = imgui(c.bar);
    colors[ImGuiCol_TitleBgActive] = imgui(c.bar);
    colors[ImGuiCol_TitleBgCollapsed] = imgui(c.bar);
    colors[ImGuiCol_MenuBarBg] = imgui(c.bar);
    colors[ImGuiCol_ScrollbarBg] = imgui(withAlpha(c.panel, 0.0F));
    colors[ImGuiCol_ScrollbarGrab] = imgui(c.frameHovered);
    colors[ImGuiCol_ScrollbarGrabHovered] = imgui(c.frameActive);
    colors[ImGuiCol_ScrollbarGrabActive] = imgui(c.textMuted);
    colors[ImGuiCol_CheckMark] = imgui(c.accent);
    colors[ImGuiCol_SliderGrab] = imgui(c.text);
    colors[ImGuiCol_SliderGrabActive] = imgui(c.accent);
    colors[ImGuiCol_Button] = imgui(c.frame);
    colors[ImGuiCol_ButtonHovered] = imgui(c.frameHovered);
    colors[ImGuiCol_ButtonActive] = imgui(c.frameActive);
    colors[ImGuiCol_Header] = imgui(c.selection);
    colors[ImGuiCol_HeaderHovered] = imgui(c.frameHovered);
    colors[ImGuiCol_HeaderActive] = imgui(c.selection);
    colors[ImGuiCol_Separator] = imgui(c.border);
    colors[ImGuiCol_SeparatorHovered] = imgui(c.accentHovered);
    colors[ImGuiCol_SeparatorActive] = imgui(c.accent);
    colors[ImGuiCol_ResizeGrip] = imgui(withAlpha(c.frame, 0.0F));
    colors[ImGuiCol_ResizeGripHovered] = imgui(c.accentHovered);
    colors[ImGuiCol_ResizeGripActive] = imgui(c.accent);
    colors[ImGuiCol_InputTextCursor] = imgui(c.text);
    colors[ImGuiCol_Tab] = imgui(c.bar);
    colors[ImGuiCol_TabHovered] = imgui(c.frameHovered);
    colors[ImGuiCol_TabSelected] = imgui(c.panel);
    colors[ImGuiCol_TabSelectedOverline] = imgui(c.accent);
    colors[ImGuiCol_TabDimmed] = imgui(c.bar);
    colors[ImGuiCol_TabDimmedSelected] = imgui(c.panel);
    colors[ImGuiCol_TabDimmedSelectedOverline] = imgui(withAlpha(c.accent, 0.0F));
    colors[ImGuiCol_DockingPreview] = imgui(withAlpha(c.accent, 0.5F));
    colors[ImGuiCol_DockingEmptyBg] = imgui(c.window);
    colors[ImGuiCol_PlotLines] = imgui(c.accent);
    colors[ImGuiCol_PlotLinesHovered] = imgui(c.accentHovered);
    colors[ImGuiCol_PlotHistogram] = imgui(c.accent);
    colors[ImGuiCol_PlotHistogramHovered] = imgui(c.accentHovered);
    colors[ImGuiCol_TableHeaderBg] = imgui(c.bar);
    colors[ImGuiCol_TableBorderStrong] = imgui(c.border);
    colors[ImGuiCol_TableBorderLight] = imgui(c.border);
    colors[ImGuiCol_TableRowBg] = imgui(withAlpha(c.frame, 0.0F));
    colors[ImGuiCol_TableRowBgAlt] = imgui(withAlpha(c.frame, 0.25F));
    colors[ImGuiCol_TextLink] = imgui(c.accent);
    colors[ImGuiCol_TextSelectedBg] = imgui(withAlpha(c.accent, 0.35F));
    colors[ImGuiCol_TreeLines] = imgui(c.border);
    colors[ImGuiCol_DragDropTarget] = imgui(c.accent);
    colors[ImGuiCol_DragDropTargetBg] = imgui(withAlpha(c.accent, 0.15F));
    colors[ImGuiCol_UnsavedMarker] = imgui(c.accent);
    colors[ImGuiCol_NavCursor] = imgui(c.accent);
    colors[ImGuiCol_NavWindowingHighlight] = imgui(c.accent);
    colors[ImGuiCol_NavWindowingDimBg] = imgui(withAlpha(c.window, 0.6F));
    colors[ImGuiCol_ModalWindowDimBg] = imgui(withAlpha(c.window, 0.6F));
}

} // namespace teserra::editor
