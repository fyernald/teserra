#pragma once

// The one place that knows the markup's syntax (ADR-0045): reads a marked-up string piece by piece, for
// parseMarkup() and for TypedText, which types over the source and must not stop inside a tag.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <string_view>

namespace teserra::scene {

/// A tag, or one character that shows.
struct MarkupPiece {
    enum class Kind : u8 {
        Character,
        ColorOpen,
        ColorClose,
    };
    Kind kind = Kind::Character;
    /// The bytes that show; empty for a tag.
    std::string_view shown;
    /// The character's code point; 0 for a tag.
    u32 codepoint = 0;
    /// The color of a ColorOpen, in linear values.
    Color color{};
    /// The whole tag, when this character is the '[' of one that is not known or not valid.
    std::string_view invalidTag;
};

class MarkupReader {
public:
    explicit MarkupReader(std::string_view source) noexcept
        : m_source(source) {}

    /// Reads the next piece; false at the end of the source.
    bool next(MarkupPiece& piece) noexcept;

    /// The byte of the source after the last piece.
    [[nodiscard]] usize position() const noexcept { return m_position; }

private:
    std::string_view m_source;
    usize m_position = 0;
    // Colors open now: a closing tag without one is not valid.
    u32 m_open = 0;
};

} // namespace teserra::scene
