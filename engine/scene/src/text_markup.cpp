#include <teserra/scene/text_markup.hpp>

#include <teserra/renderer/text_layout.hpp>

#include "markup_reader.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <optional>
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

// An sRGB channel, 0 to 255, as a linear value.
f32 linearChannel(u32 channel) noexcept {
    const f32 value = static_cast<f32>(channel) / 255.0F;
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

Color colorOf(u32 rgb, u32 alpha) noexcept {
    return {.r = linearChannel((rgb >> 16U) & 0xFFU),
            .g = linearChannel((rgb >> 8U) & 0xFFU),
            .b = linearChannel(rgb & 0xFFU),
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

// Closes the run that is open, if it has any text.
void endRun(MarkupResult& out, u32 begin, const Color& color) {
    const auto end = static_cast<u32>(out.plain.size());
    if (end > begin) {
        out.runs.push_back({.begin = begin, .end = end, .color = color});
    }
}

} // namespace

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
        const std::string_view tag = rest.substr(0, close);
        const usize after = start + close + 2;
        constexpr std::string_view kColor = "color=";
        if (tag == "/color" && m_open > 0) {
            --m_open;
            m_position = after;
            piece.kind = MarkupPiece::Kind::ColorClose;
            return true;
        }
        if (tag.starts_with(kColor)) {
            if (const std::optional<Color> color = parseColor(tag.substr(kColor.size()))) {
                ++m_open;
                m_position = after;
                piece.kind = MarkupPiece::Kind::ColorOpen;
                piece.color = *color;
                return true;
            }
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
    out.errors.clear();
    out.open.clear();
    MarkupReader reader(source);
    MarkupPiece piece;
    u32 begin = 0; // of the run of out.open.back()
    while (reader.next(piece)) {
        switch (piece.kind) {
            case MarkupPiece::Kind::Character:
                if (!piece.invalidTag.empty()) {
                    const auto at = static_cast<u32>(reader.position() - 1);
                    out.errors.push_back(
                        {.begin = at, .end = at + static_cast<u32>(piece.invalidTag.size())});
                }
                out.plain.append(piece.shown);
                break;
            case MarkupPiece::Kind::ColorOpen:
                if (!out.open.empty()) {
                    endRun(out, begin, out.open.back());
                }
                begin = static_cast<u32>(out.plain.size());
                out.open.push_back(piece.color);
                break;
            case MarkupPiece::Kind::ColorClose:
                endRun(out, begin, out.open.back());
                begin = static_cast<u32>(out.plain.size());
                out.open.pop_back();
                break;
        }
    }
    if (!out.open.empty()) {
        endRun(out, begin, out.open.back());
    }
}

} // namespace teserra::scene
