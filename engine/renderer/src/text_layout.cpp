#include <teserra/renderer/text_layout.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <span>

namespace teserra::renderer {

namespace {

constexpr u32 kReplacement = 0xFFFD;
constexpr usize kNoBreak = std::numeric_limits<usize>::max();

// A code point's glyph and the font of the chain it comes from.
struct ChainGlyph {
    const GlyphMetrics* glyph = nullptr;
    u32 font = 0;
};

// The glyph of the first font that has one. Without any, the fallback glyph of the first font that has one is
// used, and the code point is listed once in `missing`.
ChainGlyph findInChain(std::span<const FontData* const> fonts, u32 codepoint, std::vector<u32>& missing) {
    for (usize i = 0; i < fonts.size(); ++i) {
        if (fonts[i] == nullptr) {
            continue;
        }
        if (const GlyphMetrics* glyph = fonts[i]->find(codepoint); glyph != nullptr) {
            return {.glyph = glyph, .font = static_cast<u32>(i)};
        }
    }
    if (std::ranges::find(missing, codepoint) == missing.end()) {
        missing.push_back(codepoint);
    }
    for (usize i = 0; i < fonts.size(); ++i) {
        if (fonts[i] == nullptr) {
            continue;
        }
        if (const GlyphMetrics* glyph = fonts[i]->fallback(); glyph != nullptr) {
            return {.glyph = glyph, .font = static_cast<u32>(i)};
        }
    }
    return {};
}

} // namespace

u32 decodeUtf8(std::string_view text, usize& offset) noexcept {
    const auto byte = [&](usize at) { return static_cast<u8>(text[at]); };
    const u8 lead = byte(offset);
    usize length = 0;
    u32 codepoint = 0;
    if (lead < 0x80U) {
        ++offset;
        return lead;
    }
    if ((lead & 0xE0U) == 0xC0U) {
        length = 2;
        codepoint = lead & 0x1FU;
    } else if ((lead & 0xF0U) == 0xE0U) {
        length = 3;
        codepoint = lead & 0x0FU;
    } else if ((lead & 0xF8U) == 0xF0U) {
        length = 4;
        codepoint = lead & 0x07U;
    } else {
        ++offset;
        return kReplacement;
    }
    if (offset + length > text.size()) {
        ++offset;
        return kReplacement;
    }
    for (usize i = 1; i < length; ++i) {
        const u8 next = byte(offset + i);
        if ((next & 0xC0U) != 0x80U) {
            ++offset;
            return kReplacement;
        }
        codepoint = (codepoint << 6U) | (next & 0x3FU);
    }
    // Overlong forms, surrogates and values past U+10FFFF are invalid.
    constexpr std::array<u32, 5> kMinimum{0, 0, 0x80, 0x800, 0x10000};
    if (codepoint < kMinimum[length] || (codepoint >= 0xD800U && codepoint <= 0xDFFFU) ||
        codepoint > 0x10FFFFU) {
        ++offset;
        return kReplacement;
    }
    offset += length;
    return codepoint;
}

void layoutText(const FontData& font, std::string_view text, const TextLayoutOptions& options,
                TextLayout& out) {
    const std::array<const FontData*, 1> chain{&font};
    layoutText(chain, text, options, out);
}

void layoutText(std::span<const FontData* const> fonts, std::string_view text,
                const TextLayoutOptions& options, TextLayout& out) {
    out.glyphs.clear();
    out.lineWidths.clear();
    out.missing.clear();
    out.size = Vec2{0.0F};
    out.lineCount = 0;
    const auto first = std::ranges::find_if(fonts, [](const FontData* font) { return font != nullptr; });
    if (text.empty() || first == fonts.end()) {
        return;
    }
    const FontData& font = **first; // sets the lines
    const f32 size = options.size;
    const f32 wrap = options.wrapWidth;

    // The current line: where its glyphs start, the pen, and the width up to its last visible glyph.
    usize lineStart = 0;
    f32 pen = 0.0F;
    f32 inkWidth = 0.0F;
    bool lineHasGlyphs = false; // anything but spaces since the line began
    // The last place this line may wrap: the first glyph after a space, and the widths around the space.
    usize breakGlyph = kNoBreak;
    f32 widthBeforeBreak = 0.0F;
    f32 penAfterBreak = 0.0F;
    u32 previous = 0;
    u32 previousFont = 0;

    const auto finishLine = [&](usize end, f32 width) {
        for (usize i = lineStart; i < end; ++i) {
            out.glyphs[i].line = out.lineCount;
        }
        out.lineWidths.push_back(width);
        ++out.lineCount;
        lineStart = end;
        breakGlyph = kNoBreak;
    };

    usize offset = 0;
    while (offset < text.size()) {
        const auto source = static_cast<u32>(offset);
        const u32 codepoint = decodeUtf8(text, offset);
        if (codepoint == '\n') {
            finishLine(out.glyphs.size(), inkWidth);
            pen = 0.0F;
            inkWidth = 0.0F;
            lineHasGlyphs = false;
            previous = 0;
            continue;
        }
        const auto [glyph, glyphFont] = findInChain(fonts, codepoint, out.missing);
        if (glyph == nullptr) {
            previous = 0;
            continue;
        }
        // Kerning is a font's own: between glyphs of two fonts there is none.
        const f32 kerning = previous != 0 && previousFont == glyphFont
                                ? fonts[glyphFont]->kerningBetween(previous, glyph->codepoint) * size
                                : 0.0F;
        const f32 advance = glyph->advance * size;
        if (codepoint == ' ') {
            if (lineHasGlyphs) {
                breakGlyph = out.glyphs.size();
                widthBeforeBreak = inkWidth;
                penAfterBreak = pen + kerning + advance;
            }
            pen += kerning + advance;
            previous = codepoint;
            previousFont = glyphFont;
            continue;
        }

        f32 x = pen + kerning;
        if (wrap > 0.0F && lineHasGlyphs && x + (glyph->planeMax.x * size) > wrap) {
            if (breakGlyph != kNoBreak) {
                // The word since the last space moves to the next line.
                const usize moved = breakGlyph;
                finishLine(moved, widthBeforeBreak);
                for (usize i = moved; i < out.glyphs.size(); ++i) {
                    out.glyphs[i].min.x -= penAfterBreak;
                    out.glyphs[i].max.x -= penAfterBreak;
                }
                pen -= penAfterBreak;
                inkWidth -= penAfterBreak;
                x = pen + kerning;
            } else {
                // A word longer than a line breaks before this glyph.
                finishLine(out.glyphs.size(), inkWidth);
                pen = 0.0F;
                inkWidth = 0.0F;
                x = 0.0F;
            }
        }

        if (!glyph->isEmpty()) {
            // y is relative to the baseline for now; the final pass moves each line down.
            out.glyphs.push_back(
                PositionedGlyph{.min = {x + (glyph->planeMin.x * size), glyph->planeMin.y * size},
                                .max = {x + (glyph->planeMax.x * size), glyph->planeMax.y * size},
                                .uv = glyph->uv,
                                .font = glyphFont,
                                .source = source});
        }
        pen = x + advance;
        inkWidth = pen;
        lineHasGlyphs = true;
        previous = glyph->codepoint;
        previousFont = glyphFont;
    }
    finishLine(out.glyphs.size(), inkWidth);

    // Lines down from the top, aligned in the block's width.
    const f32 lineHeight = font.metrics.lineHeight * options.lineSpacing * size;
    const f32 ascender = font.metrics.ascender * size;
    const f32 blockWidth = wrap > 0.0F ? wrap : *std::ranges::max_element(out.lineWidths);
    for (PositionedGlyph& glyph : out.glyphs) {
        const f32 lineWidth = out.lineWidths[glyph.line];
        const f32 shift = options.align == TextAlign::Left     ? 0.0F
                          : options.align == TextAlign::Center ? (blockWidth - lineWidth) * 0.5F
                                                               : blockWidth - lineWidth;
        const f32 baseline = -ascender - (static_cast<f32>(glyph.line) * lineHeight);
        glyph.min += Vec2{shift, baseline};
        glyph.max += Vec2{shift, baseline};
    }
    out.size = Vec2{blockWidth, static_cast<f32>(out.lineCount) * lineHeight};
}

Vec2 measureText(const FontData& font, std::string_view text, const TextLayoutOptions& options) {
    thread_local TextLayout scratch;
    layoutText(font, text, options, scratch);
    return scratch.size;
}

Vec2 measureText(std::span<const FontData* const> fonts, std::string_view text,
                 const TextLayoutOptions& options) {
    thread_local TextLayout scratch;
    layoutText(fonts, text, options, scratch);
    return scratch.size;
}

} // namespace teserra::renderer
