#pragma once

// A font on the GPU (#381, ADR-0031): FontData's metrics and glyphs, its atlas as a texture, and the material
// instance its glyphs draw with. Text draws glyphs as sprites with that material (scene::Text).
//
//   assets::Asset<Font> font = registry.load<Font>("assets://fonts/Title.tfont");   // FontLoader
//   level.add<scene::Text>(label, scene::Text{.font = font, .text = "Hello"});
//   font.edit().setOutline({0, 0, 0, 1}, 0.2F);                                     // every text of the font

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font_data.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/rhi/device.hpp>

#include <span>
#include <string_view>

namespace teserra::renderer {

/// A loaded font: its data (without the atlas texels, which live on the GPU), its atlas texture and its
/// material instance.
class Font {
public:
    /// Uploads `data`'s atlas as an Rgba8Unorm texture (an asset at "<path>#atlas") and creates the font's
    /// material instance from the shared text material of its kind ("engine://materials/text_msdf" or
    /// "engine://materials/text_bitmap", made once in `registry`). `path` names the font's assets. Fails
    /// (InvalidData) for a font without an atlas, and if a GPU object cannot be created.
    [[nodiscard]] static Result<Font> create(assets::AssetRegistry& registry, rhi::Device& device,
                                             FontData data, std::string_view path);

    Font(Font&&) noexcept = default;
    Font& operator=(Font&&) noexcept = default;
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
    ~Font() = default;

    /// Metrics, glyphs and kerning; `atlasPixels` is empty.
    [[nodiscard]] const FontData& data() const noexcept { return m_data; }
    [[nodiscard]] FontKind kind() const noexcept { return m_data.kind; }
    [[nodiscard]] const assets::Asset<Texture>& atlas() const noexcept { return m_atlas; }
    /// What the font's glyphs draw with: the atlas and its parameters.
    [[nodiscard]] const MaterialInstance& material() const noexcept { return m_material; }

    /// Outlines every text of this font with `color` (linear) out to `width` of the distance range (0 to 0.5;
    /// 0 turns the outline off). MSDF fonts only; bitmap fonts ignore it.
    void setOutline(const Color& color, f32 width);

private:
    Font(FontData data, assets::Asset<Texture> atlas, MaterialInstance material) noexcept;

    FontData m_data;
    assets::Asset<Texture> m_atlas;
    MaterialInstance m_material;
};

/// Loads Font assets from .tfont files (teserra_fontc). Registered by registerAssetLoaders().
class FontLoader final : public assets::AssetLoader<Font> {
public:
    /// `device` must outlive the loader and the fonts it loads.
    explicit FontLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    [[nodiscard]] std::string_view typeName() const override { return "Font"; }
    /// {"tfont"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Font> load(assets::AssetLoadContext& context,
                                    std::span<const std::byte> bytes) override;

private:
    rhi::Device* m_device;
};

} // namespace teserra::renderer
