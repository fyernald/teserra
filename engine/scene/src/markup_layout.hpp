#pragma once

// What renderer::layoutText() needs for a Text (ADR-0045, #936), made in one place so that the extraction and
// UiTextFit lay a text out the same way.

#include <teserra/renderer/font.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/text_markup.hpp>

#include <vector>

namespace teserra::scene {

/// Fills `fonts` with the fonts to lay a text of `font` out in (the font, its fallbacks, then the variants
/// its markup uses), `data` with their data in the same order, and `runs` with the sizes and fonts of the
/// runs of `markup`: null for a text without markup.
void prepareTextLayout(const renderer::Font& font, const MarkupResult* markup,
                       std::vector<const renderer::Font*>& fonts,
                       std::vector<const renderer::FontData*>& data, std::vector<renderer::TextRun>& runs);

} // namespace teserra::scene
