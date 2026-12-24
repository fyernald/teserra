#pragma once

// The markup of a Text (ADR-0045, #923, #936, #954): tags in square brackets give a part of one string a
// color, a size, or bold or italic letters. Text::markup switches it on for a text; nothing else has to be
// called:
//
//   level.add<Text>(line, Text{.text = "The [color=gold]Lantern[/color] is out.", .markup = true});
//
//   [color=#rrggbb] ... [/color]      an sRGB color, as a paint program shows it
//   [color=#rrggbbaa] ... [/color]    with an alpha
//   [color=red] ... [/color]          a name: white, black, gray, red, orange, yellow, gold, green, cyan,
//                                     blue, purple, pink or brown, as CSS defines them
//   [size=1.5] ... [/size]            this many times as large as Text::size, from 0.1 to 10
//   [b] ... [/b]                      the font's bold variant (Font::setVariants())
//   [i] ... [/i]                      its italic variant; inside [b], the bold italic one
//   [wave] ... [/wave]                the letters go up and down, one after another
//   [shake] ... [/shake]              the letters tremble
//   [rainbow] ... [/rainbow]          the letters go through the colors, instead of a color tag's
//   [url=shop] ... [/url]             a link: with UiLinks on the UI element, a click on it sends the id
//   [img=coin]                        the image TextImages has under this name (text_images.hpp)
//   [[                                the character [
//
// Tags nest, up to 32 deep, and close in the reverse order. The innermost color and the innermost size count.
// A color multiplies Text::color, so a white text shows it as written. A font without the variant draws its
// regular letters. A tag left open ends with the text. A tag that is not known or not valid, or that closes
// another tag than the last one opened, shows as written, so a typo is seen, and is logged once.
//
// The effects move with the scene's time (a paused game holds them), and only what is drawn: the text is laid
// out as if they were not there. AccessibilitySettings::shake scales them, and at 0 nothing moves.
//
// Leave Text::markup off for what a player typed: the player could write tags.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/font.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// The effects of a part of a text, any of them together.
struct TextEffects {
    /// The letters go up and down, one after another.
    bool wave = false;
    /// The letters tremble.
    bool shake = false;
    /// The letters go through the colors of the rainbow.
    bool rainbow = false;

    /// Whether there is any effect.
    [[nodiscard]] constexpr bool any() const noexcept { return wave || shake || rainbow; }
};

/// A part of a text inside a tag.
struct MarkupRun {
    /// Its first byte in MarkupResult::plain.
    u32 begin = 0;
    /// The byte after its last one.
    u32 end = 0;
    /// The color, in linear values; white without a color tag.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// How many times as large as the text it is.
    f32 size = 1.0F;
    /// Bold, italic, both or neither.
    renderer::FontStyle style = renderer::FontStyle::Regular;
    /// How it moves.
    TextEffects effects{};
    /// The link it is part of: 1 for the first of MarkupResult::links, and so on; 0 for none.
    u32 link = 0;
    /// The image it is, a run of the one character kImageCharacter: 1 for the first of MarkupResult::images,
    /// and so on; 0 for letters.
    u32 image = 0;
};

/// A part of a marked-up string that looks like a tag and is not one.
struct MarkupError {
    /// The byte of its '[' in the source.
    u32 begin = 0;
    /// The byte after its ']'.
    u32 end = 0;
};

/// The id of a link, the `shop` of `[url=shop]`.
struct MarkupLink {
    /// Its first byte in the source.
    u32 begin = 0;
    /// The byte after its last one.
    u32 end = 0;
};

/// The name of an image, the `coin` of `[img=coin]`.
struct MarkupImage {
    /// Its first byte in the source.
    u32 begin = 0;
    /// The byte after its last one.
    u32 end = 0;
};

/// What stands for an image in MarkupResult::plain: U+FFFC, the object replacement character.
inline constexpr std::string_view kImageCharacter = "\xEF\xBF\xBC";

/// What parseMarkup() makes of a string.
struct MarkupResult {
    /// The text that shows: the source without its tags.
    std::string plain;
    /// The parts of `plain` inside tags, in order and without overlaps; what is between them is as the Text
    /// is.
    std::vector<MarkupRun> runs;
    /// The ids of the links, in order; MarkupRun::link counts them from 1.
    std::vector<MarkupLink> links;
    /// The names of the images, in order; MarkupRun::image counts them from 1.
    std::vector<MarkupImage> images;
    /// The tags that are not known or not valid, which show as written.
    std::vector<MarkupError> errors;
    /// Scratch memory of parseMarkup(), reused: what a run looks like inside each open tag.
    std::vector<MarkupRun> open;
};

/// Splits `source` into the text that shows and its runs, into `out`, whose memory is reused.
void parseMarkup(std::string_view source, MarkupResult& out);

/// Fills `tags` with the valid tags of `source` as written between their brackets, in order: "color=gold",
/// "/color". They point into `source`. For tools that compare the markup of two texts.
void markupTags(std::string_view source, std::vector<std::string_view>& tags);

} // namespace teserra::scene
