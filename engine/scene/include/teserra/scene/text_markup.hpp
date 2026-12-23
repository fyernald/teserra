#pragma once

// The markup of a Text (ADR-0045, #923): tags in square brackets color a part of one string. Text::markup
// switches it on for a text; nothing else has to be called:
//
//   level.add<Text>(line, Text{.text = "The [color=gold]Lantern[/color] is out.", .markup = true});
//
//   [color=#rrggbb] ... [/color]      an sRGB color, as a paint program shows it
//   [color=#rrggbbaa] ... [/color]    with an alpha
//   [color=red] ... [/color]          a name: white, black, gray, red, orange, yellow, gold, green, cyan,
//   blue,
//                                     purple, pink or brown, as CSS defines them
//   [[                                the character [
//
// Colors nest, and the innermost one counts. It multiplies Text::color, so a white text shows it as written.
// A tag left open ends with the text. A tag that is not known or not valid shows as written, so a typo is
// seen, and is logged once.
//
// Leave Text::markup off for what a player typed: the player could write tags.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A part of a text with a color of its own.
struct MarkupRun {
    /// Its first byte in MarkupResult::plain.
    u32 begin = 0;
    /// The byte after its last one.
    u32 end = 0;
    /// The color, in linear values.
    Color color{};
};

/// A part of a marked-up string that looks like a tag and is not one.
struct MarkupError {
    /// The byte of its '[' in the source.
    u32 begin = 0;
    /// The byte after its ']'.
    u32 end = 0;
};

/// What parseMarkup() makes of a string.
struct MarkupResult {
    /// The text that shows: the source without its tags.
    std::string plain;
    /// The parts of `plain` with a color, in order and without overlaps; what is between them has none.
    std::vector<MarkupRun> runs;
    /// The tags that are not known or not valid, which show as written.
    std::vector<MarkupError> errors;
    /// Scratch memory of parseMarkup(), reused: the colors of the open tags.
    std::vector<Color> open;
};

/// Splits `source` into the text that shows and its colored runs, into `out`, whose memory is reused.
void parseMarkup(std::string_view source, MarkupResult& out);

} // namespace teserra::scene
