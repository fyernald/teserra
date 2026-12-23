#pragma once

// A font on the GPU (#381, ADR-0031): FontData's metrics and glyphs, its atlas as a texture, and the material
// instance its glyphs draw with. Text draws glyphs as sprites with that material (scene::Text).
//
//   assets::Asset<Font> font = registry.load<Font>("assets://fonts/Title.tfont");   // FontLoader
//   level.add<scene::Text>(label, scene::Text{.font = font, .text = "Hello"});
//   font.edit().setOutline({0, 0, 0, 1}, 0.2F);                                     // every text of the font
//   font.edit().setFallbacks({cjkFont});                                            // glyphs it lacks come
//   from cjkFont
//   font.edit().setVariants({.bold = boldFont});                                    // for [b] in a Text's
//   markup

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font_data.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/rhi/device.hpp>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// A style of a part of a text.
enum class FontStyle : u8 {
    Regular = 0,
    Bold = 1,
    Italic = 2,
    BoldItalic = 3, ///< Bold and Italic.
};

class Font;

/// The fonts that draw a font's bold and italic text; leave out what a game does not have.
struct FontVariants {
    /// For bold text.
    assets::Asset<Font> bold{};
    /// For italic text.
    assets::Asset<Font> italic{};
    /// For text that is both.
    assets::Asset<Font> boldItalic{};
};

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

    /// Takes the glyph data and the atlas of `other`, which is empty afterwards.
    Font(Font&&) noexcept = default;
    /// Replaces this font with `other`, which is empty afterwards.
    Font& operator=(Font&&) noexcept = default;
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
    ~Font() = default;

    /// Metrics, glyphs and kerning; `atlasPixels` is empty.
    [[nodiscard]] const FontData& data() const noexcept { return m_data; }
    /// How the atlas is drawn: as a distance field or as plain pixels.
    [[nodiscard]] FontKind kind() const noexcept { return m_data.kind; }
    /// The atlas texture, kept loaded by the font.
    [[nodiscard]] const assets::Asset<Texture>& atlas() const noexcept { return m_atlas; }
    /// What the font's glyphs draw with: the atlas and its parameters.
    [[nodiscard]] const MaterialInstance& material() const noexcept { return m_material; }

    /// Outlines every text of this font with `color` (linear) out to `width` of the distance range (0 to 0.5;
    /// 0 turns the outline off). MSDF fonts only; bitmap fonts ignore it.
    void setOutline(const Color& color, f32 width);

    /// The fonts that draw the characters this font has no glyph for (#690), tried in this order, each
    /// followed by its own fallbacks: put the fonts of other scripts here (Cyrillic, CJK) and every text of
    /// this font shows them. A font in the list that has not loaded yet is skipped until it has. Do not list
    /// a font that lists this one: it would keep both alive.
    void setFallbacks(std::vector<assets::Asset<Font>> fonts);
    /// The fonts set with setFallbacks().
    [[nodiscard]] std::span<const assets::Asset<Font>> fallbacks() const noexcept { return m_fallbacks; }

    /// The fonts that draw this font's bold and italic text (#936), for the [b] and [i] of a Text's markup.
    /// Set them on the regular font. Do not name this font itself: it would keep itself alive.
    void setVariants(FontVariants variants);
    /// The font for text of `style`, or null when this one draws it: for Regular, and without a variant that
    /// is ready. Bold and italic text without a variant of its own takes the bold one, then the italic one.
    [[nodiscard]] const Font* variant(FontStyle style) const;

    /// Fills `out` with the fonts to lay a text out with: this one first, then its fallbacks and theirs, each
    /// once, the ones that are not ready left out. At most `kMaxChain` fonts.
    void collectChain(std::vector<const Font*>& out) const;
    /// The most fonts collectChain() gives.
    static constexpr usize kMaxChain = 8;

    /// Logs a warning the first time `codepoint` is missing from the whole chain of a text of this font (once
    /// per font and character), so a missing glyph shows in the log without flooding it.
    void reportMissingGlyph(u32 codepoint) const;
    /// What the log calls this font: the path it was created with.
    [[nodiscard]] std::string_view name() const noexcept { return m_name; }

private:
    struct MissingGlyphs;

    Font(FontData data, assets::Asset<Texture> atlas, MaterialInstance material, std::string name) noexcept;

    FontData m_data;
    assets::Asset<Texture> m_atlas;
    MaterialInstance m_material;
    std::vector<assets::Asset<Font>> m_fallbacks;
    FontVariants m_variants;
    std::string m_name;
    std::shared_ptr<MissingGlyphs> m_missing;
};

/// Loads Font assets from .tfont files (teserra_fontc). Registered by registerAssetLoaders().
class FontLoader final : public assets::AssetLoader<Font> {
public:
    /// `device` must outlive the loader and the fonts it loads.
    explicit FontLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Font".
    [[nodiscard]] std::string_view typeName() const override { return "Font"; }
    /// {"tfont"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Font> load(assets::AssetLoadContext& context,
                                    std::span<const std::byte> bytes) override;

private:
    rhi::Device* m_device;
};

} // namespace teserra::renderer
