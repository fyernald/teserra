#include "font_compiler.hpp"

#include <msdfgen.h>
#include <stb_truetype.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace teserra::fontc {

namespace {

// One glyph's distance field before packing: its texels (RGBA8, top row first) and where it sits around the
// pen.
struct BakedGlyph {
    renderer::GlyphMetrics metrics;
    u32 width = 0;
    u32 height = 0;
    std::vector<std::byte> texels;
    // Its place in the atlas, once packed.
    u32 x = 0;
    u32 y = 0;
};

// The glyph's outline as an msdfgen shape, in font units, y up.
msdfgen::Shape glyphShape(const stbtt_fontinfo& font, int glyph) {
    stbtt_vertex* vertices = nullptr;
    const int count = stbtt_GetGlyphShape(&font, glyph, &vertices);
    msdfgen::Shape shape;
    msdfgen::Contour* contour = nullptr;
    msdfgen::Point2 last;
    for (int i = 0; i < count; ++i) {
        const stbtt_vertex& vertex = vertices[i];
        const msdfgen::Point2 point(vertex.x, vertex.y);
        switch (vertex.type) {
            case STBTT_vmove:
                contour = &shape.addContour();
                break;
            case STBTT_vline:
                if (contour != nullptr) {
                    contour->addEdge(msdfgen::EdgeHolder(last, point));
                }
                break;
            case STBTT_vcurve:
                if (contour != nullptr) {
                    contour->addEdge(msdfgen::EdgeHolder(last, msdfgen::Point2(vertex.cx, vertex.cy), point));
                }
                break;
            case STBTT_vcubic:
                if (contour != nullptr) {
                    contour->addEdge(msdfgen::EdgeHolder(last, msdfgen::Point2(vertex.cx, vertex.cy),
                                                         msdfgen::Point2(vertex.cx1, vertex.cy1), point));
                }
                break;
            default:
                break;
        }
        last = point;
    }
    stbtt_FreeShape(&font, vertices);
    return shape;
}

[[nodiscard]] std::byte toByte(float value) noexcept {
    return static_cast<std::byte>(std::clamp(std::lround(value * 255.0F), 0L, 255L));
}

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    return text;
}

[[nodiscard]] bool parseCodepoint(std::string_view text, u32& out) noexcept {
    text = trim(text);
    int base = 10;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text.remove_prefix(2);
        base = 16;
    }
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return error == std::errc{} && end == text.data() + text.size() && out <= 0x10FFFFU;
}

} // namespace

std::vector<CodepointRange> defaultRanges() {
    return {{0x20, 0x7E}, {0xA0, 0xFF}, {0xFFFD, 0xFFFD}};
}

Result<std::vector<CodepointRange>> parseRanges(std::string_view text) {
    std::vector<CodepointRange> ranges;
    while (!text.empty()) {
        const usize comma = text.find(',');
        const std::string_view item = text.substr(0, comma);
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
        // A '-' after the first character separates a range ("32-126"); hex digits never contain one.
        const usize dash = item.find('-', 1);
        u32 first = 0;
        u32 last = 0;
        const bool ok = dash == std::string_view::npos ? parseCodepoint(item, first) && ((last = first), true)
                                                       : parseCodepoint(item.substr(0, dash), first) &&
                                                             parseCodepoint(item.substr(dash + 1), last);
        if (!ok || last < first) {
            return fail(ErrorCode::InvalidArgument, Module::Renderer,
                        "Invalid code point range '{}': use 32-126,160-255,0xFFFD", trim(item));
        }
        ranges.emplace_back(first, last);
    }
    if (ranges.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer, "No code point ranges given");
    }
    return ranges;
}

Result<renderer::FontData> compileFont(std::span<const std::byte> ttf, const FontCompileSettings& settings) {
    if (settings.pixelsPerEm < 4.0F || settings.pixelsPerEm > 256.0F || settings.distanceRange < 1.0F ||
        settings.atlasWidth < 64 || settings.atlasWidth > 16384) {
        return fail(ErrorCode::InvalidArgument, Module::Renderer,
                    "Font settings out of range: {} px per em (4-256), range {} (at least 1), atlas width {} "
                    "(64-16384)",
                    settings.pixelsPerEm, settings.distanceRange, settings.atlasWidth);
    }
    const auto* const data = reinterpret_cast<const unsigned char*>(ttf.data()); // NOLINT: stb reads bytes
    const int offset = ttf.empty() ? -1 : stbtt_GetFontOffsetForIndex(data, 0);
    stbtt_fontinfo font{};
    if (offset < 0 || stbtt_InitFont(&font, data, offset) == 0) {
        return fail(ErrorCode::InvalidData, Module::Renderer, "Not a TrueType or OpenType font");
    }

    const f64 emPerUnit = stbtt_ScaleForMappingEmToPixels(&font, 1.0F); // ems per font unit
    const f64 scale = settings.pixelsPerEm * emPerUnit;                 // atlas pixels per font unit
    const f64 padding = settings.distanceRange / scale;                 // in font units

    renderer::FontData result;
    result.kind = renderer::FontKind::Msdf;
    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);
    result.metrics = {.ascender = static_cast<f32>(ascent * emPerUnit),
                      .descender = static_cast<f32>(descent * emPerUnit),
                      .lineHeight = static_cast<f32>((ascent - descent + lineGap) * emPerUnit),
                      .atlasPixelsPerEm = settings.pixelsPerEm,
                      .distanceRange = settings.distanceRange};

    // Bake every glyph the font has.
    std::vector<BakedGlyph> baked;
    std::vector<std::pair<u32, int>> indices; // code point, glyph index: for kerning
    std::vector<bool> included(0x110000, false);
    for (const auto& [first, last] : settings.ranges) {
        for (u32 codepoint = first; codepoint <= last; ++codepoint) {
            const int index = stbtt_FindGlyphIndex(&font, static_cast<int>(codepoint));
            if (index == 0 || included[codepoint]) {
                continue; // the font lacks it (glyph 0 is .notdef), or a range repeated it
            }
            included[codepoint] = true;
            indices.emplace_back(codepoint, index);
            int advance = 0;
            int bearing = 0;
            stbtt_GetGlyphHMetrics(&font, index, &advance, &bearing);
            BakedGlyph& glyph = baked.emplace_back();
            glyph.metrics.codepoint = codepoint;
            glyph.metrics.advance = static_cast<f32>(advance * emPerUnit);

            msdfgen::Shape shape = glyphShape(font, index);
            if (shape.contours.empty()) {
                continue; // a space: an advance without a quad
            }
            shape.normalize();
            shape.orientContours();
            msdfgen::edgeColoringSimple(shape, 3.0);
            const msdfgen::Shape::Bounds bounds = shape.getBounds();
            glyph.width = static_cast<u32>(std::ceil((bounds.r - bounds.l + (2 * padding)) * scale));
            glyph.height = static_cast<u32>(std::ceil((bounds.t - bounds.b + (2 * padding)) * scale));
            if (glyph.width + 2 > settings.atlasWidth) {
                return fail(ErrorCode::InvalidArgument, Module::Renderer,
                            "Glyph U+{:04X} is {} px wide, more than the atlas width {}", codepoint,
                            glyph.width, settings.atlasWidth);
            }
            const msdfgen::Vector2 translate(-bounds.l + padding, -bounds.b + padding);
            msdfgen::Bitmap<float, 3> field(static_cast<int>(glyph.width), static_cast<int>(glyph.height));
            msdfgen::generateMSDF(field, shape,
                                  msdfgen::SDFTransformation(msdfgen::Projection(scale, translate),
                                                             msdfgen::Range(settings.distanceRange / scale)));
            // msdfgen's rows go up from the bottom; the atlas's go down from the top (ADR-0024).
            glyph.texels.resize(usize{glyph.width} * glyph.height * 4);
            for (u32 y = 0; y < glyph.height; ++y) {
                for (u32 x = 0; x < glyph.width; ++x) {
                    const float* texel = field(static_cast<int>(x), static_cast<int>(glyph.height - 1 - y));
                    std::byte* out = &glyph.texels[((usize{y} * glyph.width) + x) * 4];
                    out[0] = toByte(texel[0]);
                    out[1] = toByte(texel[1]);
                    out[2] = toByte(texel[2]);
                    out[3] = std::byte{255};
                }
            }
            // The bitmap covers font units [-translate, -translate + size / scale], y up.
            const f64 left = -translate.x;
            const f64 bottom = -translate.y;
            glyph.metrics.planeMin = {static_cast<f32>(left * emPerUnit),
                                      static_cast<f32>(bottom * emPerUnit)};
            glyph.metrics.planeMax = {static_cast<f32>((left + (glyph.width / scale)) * emPerUnit),
                                      static_cast<f32>((bottom + (glyph.height / scale)) * emPerUnit)};
        }
    }

    // Pack in shelves, tallest first, with a one-texel gutter so linear filtering never reads a neighbour.
    std::vector<BakedGlyph*> order;
    for (BakedGlyph& glyph : baked) {
        if (!glyph.texels.empty()) {
            order.push_back(&glyph);
        }
    }
    std::ranges::stable_sort(order,
                             [](const BakedGlyph* a, const BakedGlyph* b) { return a->height > b->height; });
    u32 shelfX = 1;
    u32 shelfY = 1;
    u32 shelfHeight = 0;
    for (BakedGlyph* glyph : order) {
        if (shelfX + glyph->width + 1 > settings.atlasWidth) {
            shelfX = 1;
            shelfY += shelfHeight + 1;
            shelfHeight = 0;
        }
        glyph->x = shelfX;
        glyph->y = shelfY;
        shelfX += glyph->width + 1;
        shelfHeight = std::max(shelfHeight, glyph->height);
    }
    const u32 atlasHeight = std::max<u32>(shelfY + shelfHeight + 1, 1);
    result.atlasSize = {settings.atlasWidth, atlasHeight};
    result.atlasPixels.assign(usize{settings.atlasWidth} * atlasHeight * 4, std::byte{0});
    const auto width = static_cast<f32>(settings.atlasWidth);
    const auto height = static_cast<f32>(atlasHeight);
    for (BakedGlyph* glyph : order) {
        for (u32 y = 0; y < glyph->height; ++y) {
            std::copy_n(glyph->texels.begin() + static_cast<std::ptrdiff_t>(usize{y} * glyph->width * 4),
                        usize{glyph->width} * 4,
                        result.atlasPixels.begin() +
                            static_cast<std::ptrdiff_t>(
                                ((usize{glyph->y + y} * settings.atlasWidth) + glyph->x) * 4));
        }
        glyph->metrics.uv = {.min = {static_cast<f32>(glyph->x) / width, static_cast<f32>(glyph->y) / height},
                             .max = {static_cast<f32>(glyph->x + glyph->width) / width,
                                     static_cast<f32>(glyph->y + glyph->height) / height}};
    }
    for (BakedGlyph& glyph : baked) {
        result.glyphs.push_back(glyph.metrics);
    }

    // Kerning between every pair of included glyphs that has some.
    for (const auto& [firstCodepoint, firstIndex] : indices) {
        for (const auto& [secondCodepoint, secondIndex] : indices) {
            const int kern = stbtt_GetGlyphKernAdvance(&font, firstIndex, secondIndex);
            if (kern != 0) {
                result.kerning.push_back({.first = firstCodepoint,
                                          .second = secondCodepoint,
                                          .advance = static_cast<f32>(kern * emPerUnit)});
            }
        }
    }
    result.sort();
    return result;
}

} // namespace teserra::fontc
