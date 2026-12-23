#pragma once

// What renderer::layoutText() needs for a Text (ADR-0045, #936), made in one place so that the extraction,
// UiTextFit and UiLinks lay a text out and place it the same way.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_markup.hpp>

#include <span>
#include <vector>

namespace teserra::scene {

/// Fills `fonts` with the fonts to lay a text of `font` out in (the font, its fallbacks, then the variants
/// its markup uses), `data` with their data in the same order, and `runs` with the sizes and fonts of the
/// runs of `markup`: null for a text without markup.
void prepareTextLayout(const renderer::Font& font, const MarkupResult* markup,
                       std::vector<const renderer::Font*>& fonts,
                       std::vector<const renderer::FontData*>& data, std::vector<renderer::TextRun>& runs);

/// Where the block of a laid-out text of `size` begins in the UI rect `rect`: its top-left corner, in UI
/// units.
[[nodiscard]] Vec2 uiTextOrigin(const Rect& rect, const Text& text, Vec2 size) noexcept;

/// The link (MarkupRun::link) at `point` of a laid-out text, from the block's top-left corner with y up; 0
/// for none. A link covers the height of its lines and the spaces between its words.
[[nodiscard]] u32 linkAt(const renderer::TextLayout& layout, std::span<const MarkupRun> runs,
                         Vec2 point) noexcept;

} // namespace teserra::scene
