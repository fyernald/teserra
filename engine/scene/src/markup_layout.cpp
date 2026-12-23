#include "markup_layout.hpp"

#include <teserra/core/types.hpp>

#include <algorithm>

namespace teserra::scene {

void prepareTextLayout(const renderer::Font& font, const MarkupResult* markup,
                       std::vector<const renderer::Font*>& fonts,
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
            runs.push_back({.begin = run.begin, .end = run.end, .size = run.size, .font = first});
        }
    }
    data.clear();
    for (const renderer::Font* const link : fonts) {
        data.push_back(&link->data());
    }
}

} // namespace teserra::scene
