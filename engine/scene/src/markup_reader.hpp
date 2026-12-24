#pragma once

// The one place that knows the markup's syntax (ADR-0045): reads a marked-up string piece by piece, for
// parseMarkup() and for TypedText, which types over the source and must not stop inside a tag.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <string_view>

namespace teserra::scene {

/// The tags there are.
enum class MarkupTag : u8 {
    Color,
    Size,
    Bold,
    Italic,
    Wave,
    Shake,
    Rainbow,
    Url,
};

/// A tag, or one character that shows; an image is a character.
struct MarkupPiece {
    enum class Kind : u8 {
        Character,
        Open,
        Close,
    };
    Kind kind = Kind::Character;
    /// The bytes that show; empty for a tag.
    std::string_view shown;
    /// The character's code point; 0 for a tag.
    u32 codepoint = 0;
    /// Which tag an Open or a Close is.
    MarkupTag tag = MarkupTag::Color;
    /// The color of an Open of Color, in linear values.
    Color color{};
    /// The size of an Open of Size.
    f32 size = 1.0F;
    /// The id of an Open of Url.
    std::string_view link;
    /// The name of the image, when this character is one.
    std::string_view image;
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
    // Tags deeper than this are not valid: the reader allocates nothing, and is copied to look ahead.
    static constexpr usize kMaxDepth = 32;

    // Reads `tag`, what is between the brackets, into `piece`; false when it is not valid here.
    bool readTag(std::string_view tag, MarkupPiece& piece) noexcept;

    std::string_view m_source;
    usize m_position = 0;
    // The tags open now: only the last one can close.
    std::array<MarkupTag, kMaxDepth> m_open{};
    usize m_depth = 0;
};

} // namespace teserra::scene
