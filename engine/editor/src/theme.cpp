#include <teserra/editor/theme.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/font_data.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/scene/ui_theme.hpp>

#include <teserra_editor/fonts.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace teserra::editor {

namespace {

constexpr usize kIconCount = static_cast<usize>(Icon::Up) + 1U;

// The rounded rectangle: kRoundedSize texels a side, its corners a quarter circle of kRoundedRadius texels,
// edged over one texel so that it stays smooth when the theme stretches its middle. Its outline is
// kFrameWidth texels of it.
constexpr u32 kRoundedSize = 16U;
constexpr f32 kRoundedRadius = 5.0F;
constexpr f32 kFrameWidth = 2.0F;

// The texels of the rounded rectangle, or, with an `outline` width, of the band that far inside its edge.
std::vector<std::byte> roundedTexels(f32 outline = 0.0F) {
    std::vector<std::byte> texels(usize{kRoundedSize} * kRoundedSize * 4U);
    const f32 size = static_cast<f32>(kRoundedSize);
    for (u32 y = 0; y < kRoundedSize; ++y) {
        for (u32 x = 0; x < kRoundedSize; ++x) {
            // How far the texel's middle is outside the rounded shape, in texels (negative inside).
            const f32 px = static_cast<f32>(x) + 0.5F;
            const f32 py = static_cast<f32>(y) + 0.5F;
            const f32 cx = std::clamp(px, kRoundedRadius, size - kRoundedRadius);
            const f32 cy = std::clamp(py, kRoundedRadius, size - kRoundedRadius);
            const f32 outside = std::hypot(px - cx, py - cy) - kRoundedRadius;
            const f32 inside = outline > 0.0F ? std::clamp(0.5F - (outside + outline), 0.0F, 1.0F) : 0.0F;
            const f32 coverage = std::clamp(0.5F - outside, 0.0F, 1.0F) - inside;
            const usize at = (usize{y} * kRoundedSize + x) * 4U;
            texels[at] = texels[at + 1U] = texels[at + 2U] = std::byte{0xFF};
            texels[at + 3U] = static_cast<std::byte>(std::lround(coverage * 255.0F));
        }
    }
    return texels;
}

Result<renderer::Font> embeddedFont(assets::AssetRegistry& registry, rhi::Device& device,
                                    std::span<const std::byte> bytes, std::string_view path) {
    TESERRA_TRY_ASSIGN(renderer::FontData data, renderer::FontData::read(bytes));
    return renderer::Font::create(registry, device, std::move(data), path);
}

// The colors of the first design: dark grays, light text, an orange accent. A rect's sprite is the engine's
// white texture, so its tint is its color.
constexpr std::string_view kEditorTheme = R"({
  "version": 1,
  "font": "editor://fonts/roboto.tfont",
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
    "axisZ": "#4381e5",
    "playing": "#4cb050"
  },
  "styles": {
    "editor": { "text": "$text" },
    "editor.window": { "tint": "$window" },
    "editor.bar": { "tint": "$bar" },
    "editor.bar.status": { "tint": "$bar", "text": "$textMuted" },
    "editor.toolbar": { "tint": "$bar" },
    "editor.panel": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$panel" },
    "editor.view": { "tint": "#ffffff" },
    "editor.axis.x": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$axisX" },
    "editor.axis.y": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$axisY" },
    "editor.axis.z": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$axisZ" },
    "editor.axis.w": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$frame" },
    "editor.stats": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "#121212cc" },
    "editor.meter": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$accent" },
    "editor.meter.track": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$field" },
    "editor.swatch": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] } },
    "editor.playing": { "sprite": { "path": "editor://textures/frame", "slice": [6, 6, 6, 6] }, "tint": "$playing" },
    "editor.playing.bar": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$playing" },
    "editor.text.playing": { "text": "$window" },
    "editor.popup": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$bar" },
    "editor.dialog": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$bar" },
    "dock.split": { "sprite": { "path": "engine://textures/white" }, "tint": "$clear" },
    "dock.bar": {
      "sprite": { "path": "engine://textures/white" },
      "states": {
        "normal": { "tint": "$window" },
        "hovered": { "tint": "$accent" },
        "pressed": { "tint": "$accent" },
        "focused": { "tint": "$window" },
        "disabled": { "tint": "$window" }
      }
    },
    "dock.area": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$panel" },
    "dock.tabs": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$field" },
    "dock.tab": {
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
      "states": {
        "normal": { "tint": "$field", "text": "$text" },
        "hovered": { "tint": "$frameHovered", "text": "$text" },
        "pressed": { "tint": "$frameActive", "text": "$text" },
        "focused": { "tint": "$frameHovered", "text": "$text" },
        "disabled": { "tint": "$field", "text": "$textMuted" },
        "on": { "tint": "$panel", "replace": true }
      }
    },
    "dock.tab.close": {
      "font": "editor://fonts/icons.tfont",
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
      "states": {
        "normal": { "tint": "$clear", "text": "$textMuted" },
        "hovered": { "tint": "$frameHovered", "text": "$text" },
        "pressed": { "tint": "$frameActive", "text": "$text" },
        "focused": { "tint": "$frameHovered", "text": "$text" },
        "disabled": { "tint": "$clear", "text": "$textMuted" }
      }
    },
    "dock.tab.mark": { "sprite": { "path": "engine://textures/white" }, "tint": "$accent" },
    "dock.content": { "sprite": { "path": "engine://textures/white" }, "tint": "$clear" },
    "dock.zone": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$selection" },
    "dock.ghost": { "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] }, "tint": "$frameActive", "text": "$text" },
    "editor.text": { "text": "$text" },
    "editor.label.tool": {
      "text": "$text",
      "states": {
        "normal": { "text": "$text" },
        "hovered": { "text": "$text" },
        "pressed": { "text": "$text" },
        "focused": { "text": "$text" },
        "disabled": { "text": "$textMuted" }
      }
    },
    "editor.text.muted": { "text": "$textMuted" },
    "editor.text.accent": { "text": "$accent" },
    "editor.text.warning": { "text": "$warning" },
    "editor.text.error": { "text": "$error" },
    "editor.icon": {
      "font": "editor://fonts/icons.tfont",
      "text": "$text",
      "states": {
        "normal": { "text": "$text" },
        "hovered": { "text": "$text" },
        "pressed": { "text": "$text" },
        "focused": { "text": "$text" },
        "disabled": { "text": "$textMuted" }
      }
    },
    "editor.icon.muted": {
      "text": "$textMuted",
      "states": {
        "normal": { "text": "$textMuted" },
        "hovered": { "text": "$textMuted" },
        "pressed": { "text": "$textMuted" },
        "focused": { "text": "$textMuted" },
        "disabled": { "text": "$textMuted" }
      }
    },
    "editor.icon.accent": {
      "text": "$accent",
      "states": {
        "normal": { "text": "$accent" },
        "hovered": { "text": "$accent" },
        "pressed": { "text": "$accent" },
        "focused": { "text": "$accent" },
        "disabled": { "text": "$textMuted" }
      }
    },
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
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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
    "editor.button.icon": { "font": "editor://fonts/icons.tfont" },
    "editor.tool": {
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
      "states": {
        "normal": { "tint": "$field" },
        "hovered": { "tint": "$fieldHovered" },
        "pressed": { "tint": "$frameActive" },
        "focused": { "tint": "$fieldHovered" },
        "disabled": { "tint": "$field" },
        "on": { "tint": "#ffffff" }
      }
    },
    "editor.row": {
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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
      "font": "editor://fonts/icons.tfont",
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
      "sprite": { "path": "editor://textures/rounded", "slice": [6, 6, 6, 6] },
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

EditorAssets loadEditorAssets(assets::AssetRegistry& registry, rhi::Device& device) {
    EditorAssets made{.white = renderer::whiteTexture(registry, device)};
    made.rounded = registry.load<renderer::Texture>(kRoundedTexturePath, [&]() -> Result<renderer::Texture> {
        const std::vector<std::byte> texels = roundedTexels();
        return renderer::Texture::create(device, UVec2{kRoundedSize}, texels, rhi::Format::Rgba8Srgb,
                                         kRoundedTexturePath);
    });
    made.frame = registry.load<renderer::Texture>(kFrameTexturePath, [&]() -> Result<renderer::Texture> {
        const std::vector<std::byte> texels = roundedTexels(kFrameWidth);
        return renderer::Texture::create(device, UVec2{kRoundedSize}, texels, rhi::Format::Rgba8Srgb,
                                         kFrameTexturePath);
    });
    made.font = registry.load<renderer::Font>(kEditorFontPath, [&] {
        return embeddedFont(registry, device, fonts::kRobotoRegularTtf, kEditorFontPath);
    });
    made.icons = registry.load<renderer::Font>(kEditorIconFontPath, [&] {
        return embeddedFont(registry, device, fonts::kLucideTtf, kEditorIconFontPath);
    });
    return made;
}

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

char32_t iconCodepoint(Icon icon) noexcept {
    // The codepoints of Lucide's font (Lucide 0.460.0, engine/editor/fonts/Lucide.ttf), as its info.json
    // names them; the build compiles only these into the atlas (engine/editor/CMakeLists.txt).
    switch (icon) {
        case Icon::None:
            return 0U;
        case Icon::NewFile:
            return U'\xE0CD';
        case Icon::Open:
            return U'\xE247';
        case Icon::Save:
            return U'\xE151';
        case Icon::Undo:
            return U'\xE2A1';
        case Icon::Redo:
            return U'\xE2A0';
        case Icon::Select:
            return U'\xE1C3';
        case Icon::Move:
            return U'\xE125';
        case Icon::Rotate:
            return U'\xE14D';
        case Icon::Scale:
            return U'\xE2EC';
        case Icon::Grid:
            return U'\xE0EC';
        case Icon::Snap:
            return U'\xE2B5';
        case Icon::Play:
            return U'\xE140';
        case Icon::Pause:
            return U'\xE132';
        case Icon::Step:
            return U'\xE3EE';
        case Icon::Search:
            return U'\xE155';
        case Icon::Add:
            return U'\xE141';
        case Icon::Folder:
            return U'\xE0DC';
        case Icon::Entity:
            return U'\xE065';
        case Icon::Camera:
            return U'\xE068';
        case Icon::Sprite:
            return U'\xE0F9';
        case Icon::Tilemap:
            return U'\xE114';
        case Icon::Light:
            return U'\xE1C2';
        case Icon::Sound:
            return U'\xE1AB';
        case Icon::Text:
            return U'\xE198';
        case Icon::Prefab:
            return U'\xE12D';
        case Icon::Particles:
            return U'\xE417';
        case Icon::Interface:
            return U'\xE207';
        case Icon::Body:
            return U'\xE349';
        case Icon::Collider:
            return U'\xE1CB';
        case Icon::Component:
            return U'\xE2AD';
        case Icon::Visible:
            return U'\xE0BE';
        case Icon::Hidden:
            return U'\xE0BF';
        case Icon::Warning:
            return U'\xE193';
        case Icon::Error:
            return U'\xE088';
        case Icon::Close:
            return U'\xE1B2';
        case Icon::Collapsed:
            return U'\xE073';
        case Icon::Expanded:
            return U'\xE071';
        case Icon::Layout:
            return U'\xE105';
        case Icon::Check:
            return U'\xE070';
        case Icon::Stop:
            return U'\xE16B';
        case Icon::Slower:
            return U'\xE14B';
        case Icon::Faster:
            return U'\xE0C1';
        case Icon::Focus:
            return U'\xE29E';
        case Icon::Scene:
            return U'\xE29B';
        case Icon::Animation:
            return U'\xE0D4';
        case Icon::File:
            return U'\xE0C4';
        case Icon::Up:
            return U'\xE04E';
    }
    return 0U;
}

std::string_view iconText(Icon icon) noexcept {
    // Each glyph as UTF-8: three bytes for a codepoint of the Private Use Area (U+E000 to U+F8FF).
    static const auto kTexts = [] {
        std::array<std::array<char, 4>, kIconCount> texts{};
        for (usize index = 0; index < kIconCount; ++index) {
            const char32_t codepoint = iconCodepoint(static_cast<Icon>(index));
            if (codepoint != 0U) {
                texts[index] = {static_cast<char>(0xE0U | (codepoint >> 12U)),
                                static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)),
                                static_cast<char>(0x80U | (codepoint & 0x3FU)), '\0'};
            }
        }
        return texts;
    }();
    const auto index = static_cast<usize>(icon);
    return index < kTexts.size() && kTexts[index][0] != '\0' ? std::string_view(kTexts[index].data(), 3)
                                                             : std::string_view();
}

} // namespace teserra::editor
