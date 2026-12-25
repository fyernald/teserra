#include <teserra/editor/theme.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/scene/ui_theme.hpp>

namespace teserra::editor {

namespace {

// The colors of the first design: dark grays, light text, an orange accent. A rect's sprite is the engine's
// white texture, so its tint is its color.
constexpr std::string_view kEditorTheme = R"({
  "version": 1,
  "colors": {
    "window": "#161616",
    "panel": "#2f2f2f",
    "bar": "#292929",
    "field": "#1f1f1f",
    "fieldHovered": "#262626",
    "frame": "#3a3a3a",
    "frameHovered": "#454545",
    "frameActive": "#505050",
    "border": "#121212",
    "text": "#e2e2e4",
    "textMuted": "#8e8e94",
    "accent": "#f29220",
    "accentHovered": "#ffa940",
    "selection": "#5e3f16",
    "warning": "#e8b52a",
    "error": "#e5484d",
    "clear": "#00000000",
    "axisX": "#e5483c",
    "axisY": "#52bf59",
    "axisZ": "#4381e5"
  },
  "styles": {
    "editor": { "text": "$text" },
    "editor.window": { "tint": "$window" },
    "editor.bar": { "tint": "$bar" },
    "editor.bar.status": { "tint": "$bar", "text": "$textMuted" },
    "editor.toolbar": { "tint": "$panel" },
    "editor.panel": { "tint": "$panel" },
    "editor.view": { "tint": "#ffffff" },
    "editor.popup": { "tint": "$bar" },
    "editor.dialog": { "tint": "$bar" },
    "dock.split": { "sprite": { "path": "engine://textures/white" }, "tint": "$clear" },
    "dock.bar": {
      "sprite": { "path": "engine://textures/white" },
      "states": {
        "normal": { "tint": "$border" },
        "hovered": { "tint": "$accent" },
        "pressed": { "tint": "$accent" },
        "focused": { "tint": "$border" },
        "disabled": { "tint": "$border" }
      }
    },
    "dock.area": { "sprite": { "path": "engine://textures/white" }, "tint": "$panel" },
    "dock.tabs": { "sprite": { "path": "engine://textures/white" }, "tint": "$bar" },
    "dock.tab": {
      "sprite": { "path": "engine://textures/white" },
      "states": {
        "normal": { "tint": "$bar", "text": "$textMuted" },
        "hovered": { "tint": "$frameHovered", "text": "$text" },
        "pressed": { "tint": "$frameActive", "text": "$text" },
        "focused": { "tint": "$frameHovered", "text": "$text" },
        "disabled": { "tint": "$bar", "text": "$textMuted" },
        "on": { "tint": "$panel", "replace": true }
      }
    },
    "dock.content": { "sprite": { "path": "engine://textures/white" }, "tint": "$panel" },
    "dock.zone": { "sprite": { "path": "engine://textures/white" }, "tint": "$selection" },
    "dock.ghost": { "sprite": { "path": "engine://textures/white" }, "tint": "$frameActive", "text": "$text" },
    "editor.text": { "text": "$text" },
    "editor.text.muted": { "text": "$textMuted" },
    "editor.text.warning": { "text": "$warning" },
    "editor.text.error": { "text": "$error" },
    "editor.menu": {
      "states": {
        "normal": { "tint": "$clear" },
        "hovered": { "tint": "$frameHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$frameHovered" },
        "disabled": { "tint": "$clear" },
        "on": { "tint": "$frameActive", "replace": true }
      },
      "text": "$text"
    },
    "editor.menu.item": {
      "states": {
        "normal": { "tint": "$clear" },
        "hovered": { "tint": "$selection" },
        "pressed": { "tint": "$accent" },
        "focused": { "tint": "$selection" },
        "disabled": { "tint": "$clear", "text": "$textMuted" }
      },
      "text": "$text"
    },
    "editor.button": {
      "states": {
        "normal": { "tint": "$frame" },
        "hovered": { "tint": "$frameHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$frameHovered" },
        "disabled": { "tint": "$frame", "text": "$textMuted" }
      },
      "text": "$text"
    },
    "editor.button.primary": {
      "states": {
        "normal": { "tint": "$accent" },
        "hovered": { "tint": "$accentHovered" },
        "pressed": { "tint": "$selection" },
        "focused": { "tint": "$accentHovered" },
        "disabled": { "tint": "$frame", "text": "$textMuted" }
      },
      "text": "#161616"
    },
    "editor.tool": {
      "states": {
        "normal": { "tint": "$clear" },
        "hovered": { "tint": "$frameHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$frameHovered" },
        "disabled": { "tint": "$clear", "text": "$textMuted" },
        "on": { "tint": "$selection", "replace": true }
      },
      "text": "$text"
    },
    "editor.field": {
      "states": {
        "normal": { "tint": "$field" },
        "hovered": { "tint": "$fieldHovered" },
        "pressed": { "tint": "$fieldHovered" },
        "focused": { "tint": "$field" },
        "disabled": { "tint": "$field", "text": "$textMuted" }
      },
      "text": "$text"
    },
    "editor.check": {
      "states": {
        "normal": { "tint": "$field" },
        "hovered": { "tint": "$fieldHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$fieldHovered" },
        "disabled": { "tint": "$field" },
        "on": { "tint": "$accent", "replace": true }
      }
    },
    "editor.row": {
      "states": {
        "normal": { "tint": "$clear" },
        "hovered": { "tint": "$frame" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$frame" },
        "disabled": { "tint": "$clear", "text": "$textMuted" },
        "on": { "tint": "$selection", "replace": true }
      },
      "text": "$text"
    },
    "editor.arrow": {
      "states": {
        "normal": { "tint": "$clear" },
        "hovered": { "tint": "$frameHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$clear" },
        "disabled": { "tint": "$clear" },
        "on": { "tint": "#ffffff" }
      },
      "text": "$textMuted"
    },
    "editor.header": {
      "tint": "$bar",
      "states": {
        "normal": { "tint": "$bar" },
        "hovered": { "tint": "$frame" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$frame" },
        "disabled": { "tint": "$bar" }
      },
      "text": "$text"
    }
  }
})";

} // namespace

std::string_view editorThemeText() noexcept {
    return kEditorTheme;
}

assets::Asset<scene::UiTheme> loadEditorTheme(assets::AssetRegistry& registry) {
    return registry.load<scene::UiTheme>(kEditorThemePath, [&registry]() -> Result<scene::UiTheme> {
        Result<scene::UiTheme> theme = scene::UiTheme::parse(kEditorTheme);
        if (theme) {
            // The docking's pieces draw with the white texture, which renderer::whiteTexture() made.
            theme->loadAssets([&](std::string_view path) { return registry.load<renderer::Texture>(path); },
                              [&](std::string_view path) { return registry.load<renderer::Font>(path); });
        }
        return theme;
    });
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

} // namespace teserra::editor
