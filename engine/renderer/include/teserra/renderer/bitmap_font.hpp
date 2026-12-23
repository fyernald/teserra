#pragma once

// Bitmap fonts for pixel art (#382, ADR-0031): a BMFont text file (.fnt, as written by AngelCode BMFont,
// Hiero, BMFont-compatible exporters) and its page image become FontData of kind Bitmap, drawn with nearest
// sampling.
//
//   assets::Asset<Font> pixels = registry.load<Font>("assets://fonts/tiny.fnt");    // and tiny_0.png
//   // Whole art pixels: size = the font's pixels per em / the game's pixels per world unit.
//   level.add<Text>(hud, Text{.font = pixels, .text = "HP 3", .size = 8.0F / 16.0F});
//
// One page only; the em is the font's `info size` in pixels (its absolute value), so FontData's em metrics
// apply.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/core/result.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/font_data.hpp>
#include <teserra/rhi/device.hpp>

#include <span>
#include <string>
#include <string_view>

namespace teserra::renderer {

/// The page file a BMFont text names (`page id=0 file="..."`), or InvalidData without one.
[[nodiscard]] Result<std::string> bmFontPageFile(std::string_view fnt);

/// Parses a BMFont text file with its page image (RGBA8) into a bitmap FontData: metrics and glyphs in ems of
/// `info size` pixels, kerning pairs, the page as the atlas. InvalidData for a malformed file, more than one
/// page, or a page that does not match `common scaleW / scaleH`.
[[nodiscard]] Result<FontData> parseBmFont(std::string_view fnt, const assets::ImageData& page);

/// Loads Font assets from BMFont .fnt files and their page image, read from the .fnt's directory. Registered
/// by registerAssetLoaders().
class BitmapFontLoader final : public assets::AssetLoader<Font> {
public:
    /// `device` must outlive the loader and the fonts it loads.
    explicit BitmapFontLoader(rhi::Device& device) noexcept
        : m_device(&device) {}

    /// The name of the asset type, "Font".
    [[nodiscard]] std::string_view typeName() const override { return "Font"; }
    /// {"fnt"}
    [[nodiscard]] std::span<const std::string_view> extensions() const override;
    [[nodiscard]] Result<Font> load(assets::AssetLoadContext& context,
                                    std::span<const std::byte> bytes) override;

private:
    rhi::Device* m_device;
};

} // namespace teserra::renderer
