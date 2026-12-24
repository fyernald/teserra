#include <teserra/scene/text_markup.hpp>

#include <teserra/renderer/text_layout.hpp>

#include "markup_reader.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <optional>
#include <span>
#include <system_error>

namespace teserra::scene {

namespace {

struct NamedColor {
    std::string_view name;
    u32 rgb = 0;
};

// The CSS colors of these names.
constexpr std::array<NamedColor, 13> kNamedColors{{
    {.name = "white", .rgb = 0xFFFFFF},
    {.name = "black", .rgb = 0x000000},
    {.name = "gray", .rgb = 0x808080},
    {.name = "red", .rgb = 0xFF0000},
    {.name = "orange", .rgb = 0xFFA500},
    {.name = "yellow", .rgb = 0xFFFF00},
    {.name = "gold", .rgb = 0xFFD700},
    {.name = "green", .rgb = 0x008000},
    {.name = "cyan", .rgb = 0x00FFFF},
    {.name = "blue", .rgb = 0x0000FF},
    {.name = "purple", .rgb = 0x800080},
    {.name = "pink", .rgb = 0xFFC0CB},
    {.name = "brown", .rgb = 0xA52A2A},
}};

Color colorOf(u32 rgb, u32 alpha) noexcept {
    return {.r = linearFromSrgb((rgb >> 16U) & 0xFFU),
            .g = linearFromSrgb((rgb >> 8U) & 0xFFU),
            .b = linearFromSrgb(rgb & 0xFFU),
            .a = static_cast<f32>(alpha) / 255.0F};
}

// "#rrggbb", "#rrggbbaa" or a name.
std::optional<Color> parseColor(std::string_view text) noexcept {
    if (!text.starts_with('#')) {
        for (const NamedColor& named : kNamedColors) {
            if (named.name == text) {
                return colorOf(named.rgb, 0xFF);
            }
        }
        return std::nullopt;
    }
    text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) {
        return std::nullopt;
    }
    u32 value = 0;
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto [stop, error] = std::from_chars(begin, end, value, 16);
    if (error != std::errc{} || stop != end) {
        return std::nullopt;
    }
    return text.size() == 8 ? colorOf(value >> 8U, value & 0xFFU) : colorOf(value, 0xFF);
}

// A size of kMinSize to kMaxSize.
std::optional<f32> parseSize(std::string_view text) noexcept {
    constexpr f32 kMinSize = 0.1F;
    constexpr f32 kMaxSize = 10.0F;
    f32 value = 0.0F;
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto [stop, error] = std::from_chars(begin, end, value);
    // A NaN is in no range.
    if (error != std::errc{} || stop != end || !(value >= kMinSize && value <= kMaxSize)) {
        return std::nullopt;
    }
    return value;
}

// Ends the run of the innermost open tag, if it has any text since `begin`, and gives where the next begins.
u32 endRun(MarkupResult& out, u32 begin) {
    const auto end = static_cast<u32>(out.plain.size());
    if (!out.open.empty() && end > begin) {
        MarkupRun run = out.open.back();
        run.begin = begin;
        run.end = end;
        out.runs.push_back(run);
    }
    return end;
}

// `style` with `more` added to it.
renderer::FontStyle with(renderer::FontStyle style, renderer::FontStyle more) noexcept {
    return static_cast<renderer::FontStyle>(static_cast<u8>(style) | static_cast<u8>(more));
}

} // namespace

bool MarkupReader::readTag(std::string_view tag, MarkupPiece& piece) noexcept {
    constexpr std::string_view kColor = "color=";
    constexpr std::string_view kSize = "size=";
    constexpr std::string_view kUrl = "url=";
    if (tag.starts_with('/')) {
        // By MarkupTag.
        constexpr std::array<std::string_view, 8> kClosing{"/color", "/size",  "/b",       "/i",
                                                           "/wave",  "/shake", "/rainbow", "/url"};
        if (m_depth == 0 || tag != kClosing[static_cast<usize>(m_open[m_depth - 1])]) {
            return false;
        }
        --m_depth;
        piece.kind = MarkupPiece::Kind::Close;
        piece.tag = m_open[m_depth];
        return true;
    }
    // An image has nothing inside it to close.
    constexpr std::string_view kImage = "img=";
    if (tag.starts_with(kImage) && tag.size() > kImage.size()) {
        piece.image = tag.substr(kImage.size());
        piece.shown = kImageCharacter;
        piece.codepoint = 0xFFFC;
        return true;
    }
    if (m_depth == kMaxDepth) {
        return false;
    }
    if (tag == "b") {
        piece.tag = MarkupTag::Bold;
    } else if (tag == "i") {
        piece.tag = MarkupTag::Italic;
    } else if (tag == "wave") {
        piece.tag = MarkupTag::Wave;
    } else if (tag == "shake") {
        piece.tag = MarkupTag::Shake;
    } else if (tag == "rainbow") {
        piece.tag = MarkupTag::Rainbow;
    } else if (tag.starts_with(kColor)) {
        const std::optional<Color> color = parseColor(tag.substr(kColor.size()));
        if (!color) {
            return false;
        }
        piece.tag = MarkupTag::Color;
        piece.color = *color;
    } else if (tag.starts_with(kSize)) {
        const std::optional<f32> size = parseSize(tag.substr(kSize.size()));
        if (!size) {
            return false;
        }
        piece.tag = MarkupTag::Size;
        piece.size = *size;
    } else if (tag.starts_with(kUrl)) {
        // A link needs an id, and there is no link inside a link.
        const std::span open = std::span(m_open).first(m_depth);
        if (tag.size() == kUrl.size() || std::ranges::find(open, MarkupTag::Url) != open.end()) {
            return false;
        }
        piece.tag = MarkupTag::Url;
        piece.link = tag.substr(kUrl.size());
    } else {
        return false;
    }
    piece.kind = MarkupPiece::Kind::Open;
    m_open[m_depth++] = piece.tag;
    return true;
}

bool MarkupReader::next(MarkupPiece& piece) noexcept {
    piece = {};
    if (m_position >= m_source.size()) {
        return false;
    }
    const usize start = m_position;
    if (m_source[start] != '[') {
        piece.codepoint = renderer::decodeUtf8(m_source, m_position);
        piece.shown = m_source.substr(start, m_position - start);
        return true;
    }
    const std::string_view rest = m_source.substr(start + 1);
    if (rest.starts_with('[')) {
        m_position = start + 2;
        piece.codepoint = '[';
        piece.shown = m_source.substr(start, 1);
        return true;
    }
    // A tag ends at its ']', on the same line and before another '['.
    const usize close = rest.find_first_of("[]\n");
    if (close != std::string_view::npos && rest[close] == ']') {
        const usize after = start + close + 2;
        if (readTag(rest.substr(0, close), piece)) {
            m_position = after;
            return true;
        }
        piece.invalidTag = m_source.substr(start, after - start);
    }
    m_position = start + 1;
    piece.codepoint = '[';
    piece.shown = m_source.substr(start, 1);
    return true;
}

void parseMarkup(std::string_view source, MarkupResult& out) {
    out.plain.clear();
    out.runs.clear();
    out.links.clear();
    out.images.clear();
    out.errors.clear();
    out.open.clear();
    MarkupReader reader(source);
    MarkupPiece piece;
    u32 begin = 0; // of the text since the last tag
    while (reader.next(piece)) {
        switch (piece.kind) {
            case MarkupPiece::Kind::Character:
                if (!piece.invalidTag.empty()) {
                    const auto at = static_cast<u32>(reader.position() - 1);
                    out.errors.push_back(
                        {.begin = at, .end = at + static_cast<u32>(piece.invalidTag.size())});
                }
                if (!piece.image.empty()) {
                    endRun(out, begin);
                    const auto at = static_cast<u32>(piece.image.data() - source.data());
                    out.images.push_back({.begin = at, .end = at + static_cast<u32>(piece.image.size())});
                    MarkupRun image = out.open.empty() ? MarkupRun{} : out.open.back();
                    image.begin = static_cast<u32>(out.plain.size());
                    image.end = image.begin + static_cast<u32>(piece.shown.size());
                    image.image = static_cast<u32>(out.images.size());
                    out.runs.push_back(image);
                    begin = image.end;
                }
                out.plain.append(piece.shown);
                break;
            case MarkupPiece::Kind::Open: {
                begin = endRun(out, begin);
                MarkupRun inside = out.open.empty() ? MarkupRun{} : out.open.back();
                switch (piece.tag) {
                    case MarkupTag::Color:
                        inside.color = piece.color;
                        break;
                    case MarkupTag::Size:
                        inside.size = piece.size;
                        break;
                    case MarkupTag::Bold:
                        inside.style = with(inside.style, renderer::FontStyle::Bold);
                        break;
                    case MarkupTag::Italic:
                        inside.style = with(inside.style, renderer::FontStyle::Italic);
                        break;
                    case MarkupTag::Wave:
                        inside.effects.wave = true;
                        break;
                    case MarkupTag::Shake:
                        inside.effects.shake = true;
                        break;
                    case MarkupTag::Rainbow:
                        inside.effects.rainbow = true;
                        break;
                    case MarkupTag::Url: {
                        const auto at = static_cast<u32>(piece.link.data() - source.data());
                        out.links.push_back({.begin = at, .end = at + static_cast<u32>(piece.link.size())});
                        inside.link = static_cast<u32>(out.links.size());
                        break;
                    }
                }
                out.open.push_back(inside);
                break;
            }
            case MarkupPiece::Kind::Close:
                begin = endRun(out, begin);
                out.open.pop_back();
                break;
        }
    }
    endRun(out, begin);
}

void markupTags(std::string_view source, std::vector<std::string_view>& tags) {
    tags.clear();
    MarkupReader reader(source);
    MarkupPiece piece;
    usize begin = 0;
    while (reader.next(piece)) {
        if (piece.kind != MarkupPiece::Kind::Character || !piece.image.empty()) {
            tags.push_back(source.substr(begin + 1, reader.position() - begin - 2));
        }
        begin = reader.position();
    }
}

} // namespace teserra::scene
