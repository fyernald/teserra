#include "markup_layout.hpp"

#include <teserra/core/types.hpp>

#include <algorithm>

namespace teserra::scene {

const TextImage* textImageOf(const MarkupRun& run, const MarkupResult& markup, std::string_view source,
                             const TextImages* images) noexcept {
    if (run.image == 0 || images == nullptr) {
        return nullptr;
    }
    const MarkupImage& named = markup.images[run.image - 1];
    const std::string_view name = source.substr(named.begin, named.end - named.begin);
    const auto found =
        std::ranges::find_if(images->images, [&](const TextImage& image) { return image.name == name; });
    return found != images->images.end() ? &*found : nullptr;
}

void prepareTextLayout(const renderer::Font& font, const MarkupResult* markup, std::string_view source,
                       const TextImages* images, std::vector<const renderer::Font*>& fonts,
                       std::vector<const renderer::FontData*>& data, std::vector<renderer::TextRun>& runs) {
    font.collectChain(fonts);
    runs.clear();
    if (markup != nullptr) {
        for (const MarkupRun& run : markup->runs) {
            u32 first = 0;
            if (const renderer::Font* const variant = font.variant(run.style); variant != nullptr) {
                const auto found = std::ranges::find(fonts, variant);
                first = static_cast<u32>(found - fonts.begin());
                if (found == fonts.end()) {
                    fonts.push_back(variant);
                }
            }
            const TextImage* const image = textImageOf(run, *markup, source, images);
            runs.push_back({.begin = run.begin,
                            .end = run.end,
                            .size = run.size,
                            .font = first,
                            .box = image != nullptr ? image->size : Vec2{0.0F},
                            .boxBottom = image != nullptr ? image->bottom : 0.0F});
        }
    }
    data.clear();
    for (const renderer::Font* const link : fonts) {
        data.push_back(&link->data());
    }
}

Vec2 uiTextOrigin(const Rect& outer, const Text& text, Vec2 size, const Vec4& padding) noexcept {
    const Rect rect{.position = {outer.position.x + padding.x, outer.position.y + padding.y},
                    .size = {std::max(outer.size.x - padding.x - padding.z, 0.0F),
                             std::max(outer.size.y - padding.y - padding.w, 0.0F)}};
    // Text::pivot (top-left origin) maps that point of the block onto the same point of the rect.
    const Vec2 anchor{rect.position.x + (text.pivot.x * rect.size.x),
                      rect.position.y + rect.size.y - (text.pivot.y * rect.size.y)};
    return anchor + Vec2{-text.pivot.x * size.x, text.pivot.y * size.y};
}

u32 linkAt(const renderer::TextLayout& layout, std::span<const MarkupRun> runs, Vec2 point) noexcept {
    // The line at the point: the lines share the block's height by their scales.
    f32 scales = 0.0F;
    for (const f32 scale : layout.lineScales) {
        scales += scale;
    }
    if (scales <= 0.0F || point.y > 0.0F || point.y <= -layout.size.y) {
        return 0;
    }
    const f32 unit = layout.size.y / scales;
    u32 line = 0;
    f32 bottom = 0.0F;
    for (const f32 scale : layout.lineScales) {
        bottom -= scale * unit;
        if (point.y > bottom) {
            break;
        }
        ++line;
    }
    // The stretch of each link on that line, from its first glyph to its last.
    u32 current = 0;
    f32 from = 0.0F;
    f32 to = 0.0F;
    for (const renderer::PositionedGlyph& glyph : layout.glyphs) {
        if (glyph.line != line) {
            continue;
        }
        while (!runs.empty() && glyph.source >= runs.front().end) {
            runs = runs.subspan(1);
        }
        const u32 link = !runs.empty() && glyph.source >= runs.front().begin ? runs.front().link : 0;
        if (link != current) {
            if (current != 0 && point.x >= from && point.x < to) {
                return current;
            }
            current = link;
            from = glyph.min.x;
        }
        to = glyph.max.x;
    }
    return current != 0 && point.x >= from && point.x < to ? current : 0;
}

} // namespace teserra::scene
