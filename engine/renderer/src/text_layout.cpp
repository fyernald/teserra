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

// The glyph of the font `preferred`, or else of the first font that has one. Without any, the fallback glyph
// of the first font that has one is used, and the code point is listed once in `missing`.
ChainGlyph findInChain(std::span<const FontData* const> fonts, u32 preferred, u32 codepoint,
                       std::vector<u32>& missing) {
    if (preferred < fonts.size() && fonts[preferred] != nullptr) {
        if (const GlyphMetrics* glyph = fonts[preferred]->find(codepoint); glyph != nullptr) {
            return {.glyph = glyph, .font = preferred};
        }
    }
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
    layoutText(fonts, text, options, std::span<const TextRun>{}, out);
}

void layoutText(std::span<const FontData* const> fonts, std::string_view text,
                const TextLayoutOptions& options, std::span<const TextRun> runs, TextLayout& out) {
    out.glyphs.clear();
    out.lineWidths.clear();
    out.lineScales.clear();
    out.missing.clear();
    out.size = Vec2{0.0F};
    out.lineCount = 0;
    const auto first = std::ranges::find_if(fonts, [](const FontData* font) { return font != nullptr; });
    if (text.empty() || first == fonts.end()) {
        return;
    }
    const FontData& font = **first; // sets the lines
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
    f32 previousScale = 1.0F;
    // The largest run on the line up to its last break, and after it.
    f32 scaleBeforeBreak = 0.0F;
    f32 scaleAfterBreak = 0.0F;

    const auto finishLine = [&](usize end, f32 width, f32 scale) {
        for (usize i = lineStart; i < end; ++i) {
            out.glyphs[i].line = out.lineCount;
        }
        out.lineWidths.push_back(width);
        out.lineScales.push_back(scale);
        ++out.lineCount;
        lineStart = end;
        breakGlyph = kNoBreak;
    };

    usize offset = 0;
    while (offset < text.size()) {
        const auto source = static_cast<u32>(offset);
        while (!runs.empty() && source >= runs.front().end) {
            runs = runs.subspan(1);
        }
        const TextRun run = !runs.empty() && source >= runs.front().begin ? runs.front() : TextRun{};
        const f32 size = options.size * run.size;
        const u32 codepoint = decodeUtf8(text, offset);
        if (codepoint == '\n') {
            // An empty line is as tall as the run its line break is in.
            const f32 scale = std::max(scaleBeforeBreak, scaleAfterBreak);
            finishLine(out.glyphs.size(), inkWidth, scale > 0.0F ? scale : run.size);
            scaleBeforeBreak = 0.0F;
            scaleAfterBreak = 0.0F;
            pen = 0.0F;
            inkWidth = 0.0F;
            lineHasGlyphs = false;
            previous = 0;
            continue;
        }
        const bool isBox = run.box.x > 0.0F && run.box.y > 0.0F;
        const GlyphMetrics box{.codepoint = codepoint,
                               .advance = run.box.x,
                               .planeMin = {0.0F, run.boxBottom},
                               .planeMax = {run.box.x, run.boxBottom + run.box.y}};
        const auto [glyph, glyphFont] =
            isBox ? ChainGlyph{.glyph = &box} : findInChain(fonts, run.font, codepoint, out.missing);
        if (glyph == nullptr) {
            previous = 0;
            continue;
        }
        // Kerning is a font's own: between glyphs of two fonts, or of two sizes, there is none.
        const f32 kerning = !isBox && previous != 0 && previousFont == glyphFont && previousScale == run.size
                                ? fonts[glyphFont]->kerningBetween(previous, glyph->codepoint) * size
                                : 0.0F;
        const f32 advance = glyph->advance * size;
        if (codepoint == ' ' && !isBox) {
            if (lineHasGlyphs) {
                breakGlyph = out.glyphs.size();
                widthBeforeBreak = inkWidth;
                penAfterBreak = pen + kerning + advance;
                scaleBeforeBreak = std::max({scaleBeforeBreak, scaleAfterBreak, run.size});
                scaleAfterBreak = 0.0F;
            } else {
                scaleAfterBreak = std::max(scaleAfterBreak, run.size);
            }
            pen += kerning + advance;
            previous = codepoint;
            previousFont = glyphFont;
            previousScale = run.size;
            continue;
        }

        f32 x = pen + kerning;
        if (wrap > 0.0F && lineHasGlyphs && x + (glyph->planeMax.x * size) > wrap) {
            if (breakGlyph != kNoBreak) {
                // The word since the last space moves to the next line.
                const usize moved = breakGlyph;
                finishLine(moved, widthBeforeBreak, scaleBeforeBreak);
                scaleBeforeBreak = 0.0F; // what came after the break is the new line
                for (usize i = moved; i < out.glyphs.size(); ++i) {
                    out.glyphs[i].min.x -= penAfterBreak;
                    out.glyphs[i].max.x -= penAfterBreak;
                }
                pen -= penAfterBreak;
                inkWidth -= penAfterBreak;
                x = pen + kerning;
            } else {
                // A word longer than a line breaks before this glyph.
                finishLine(out.glyphs.size(), inkWidth, scaleAfterBreak);
                scaleAfterBreak = 0.0F;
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
        scaleAfterBreak = std::max(scaleAfterBreak, run.size);
        previous = isBox ? 0 : glyph->codepoint;
        previousFont = glyphFont;
        previousScale = run.size;
    }
    const f32 lastScale = std::max(scaleBeforeBreak, scaleAfterBreak);
    finishLine(out.glyphs.size(), inkWidth, lastScale > 0.0F ? lastScale : 1.0F);

    // Lines down from the top, aligned in the block's width.
    const f32 lineHeight = font.metrics.lineHeight * options.lineSpacing * options.size;
    const f32 ascender = font.metrics.ascender * options.size;
    const f32 blockWidth = wrap > 0.0F ? wrap : *std::ranges::max_element(out.lineWidths);
    // The lines above the glyph's, counted in lines of size 1. The glyphs are in the order of the lines.
    u32 line = 0;
    f32 linesAbove = 0.0F;
    for (PositionedGlyph& glyph : out.glyphs) {
        for (; line < glyph.line; ++line) {
            linesAbove += out.lineScales[line];
        }
        const f32 lineWidth = out.lineWidths[glyph.line];
        const f32 shift = options.align == TextAlign::Left     ? 0.0F
                          : options.align == TextAlign::Center ? (blockWidth - lineWidth) * 0.5F
                                                               : blockWidth - lineWidth;
        const f32 baseline = (-ascender * out.lineScales[line]) - (linesAbove * lineHeight);
        glyph.min += Vec2{shift, baseline};
        glyph.max += Vec2{shift, baseline};
    }
    for (; line < out.lineCount; ++line) {
        linesAbove += out.lineScales[line];
    }
    out.size = Vec2{blockWidth, linesAbove * lineHeight};
}

Vec2 measureText(const FontData& font, std::string_view text, const TextLayoutOptions& options) {
    thread_local TextLayout scratch;
    layoutText(font, text, options, scratch);
    return scratch.size;
}

Vec2 measureText(std::span<const FontData* const> fonts, std::string_view text,
                 const TextLayoutOptions& options) {
    return measureText(fonts, text, options, std::span<const TextRun>{});
}

Vec2 measureText(std::span<const FontData* const> fonts, std::string_view text,
                 const TextLayoutOptions& options, std::span<const TextRun> runs) {
    thread_local TextLayout scratch;
    layoutText(fonts, text, options, runs, scratch);
    return scratch.size;
}

} // namespace teserra::renderer
