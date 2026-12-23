#include <teserra/scene/typed_text.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/time.hpp>

#include "markup_reader.hpp"

namespace teserra::scene {

namespace {

// How long to wait after `codepoint`, in the units of the punctuation pause.
f32 pauseAfter(u32 codepoint) noexcept {
    switch (codepoint) {
        case '.':
        case '!':
        case '?':
        case 0x2026: // …
        case 0x3002: // 。
        case 0xFF01: // ！
        case 0xFF1F: // ？
            return 1.0F;
        case ',':
        case ';':
        case ':':
        case 0x3001: // 、
        case 0xFF0C: // ，
            return 0.5F;
        default:
            return 0.0F;
    }
}

// Walks over the characters of a typed text from where it stands. In a text with markup a tag takes no time
// and is never cut: a character comes with the tags before it and after it.
class TypingCursor {
public:
    TypingCursor(std::string_view text, usize shown, bool markup) noexcept
        : m_text(text), m_position(shown), m_reader(text), m_markup(markup) {
        if (markup) {
            // From the start, since what a bracket means depends on what is before it.
            MarkupPiece piece;
            while (m_reader.position() < shown && m_reader.next(piece)) {
                remember(piece);
            }
            m_position = m_reader.position();
            return;
        }
        if (shown > 0) {
            usize start = shown - 1;
            while (start > 0 && (static_cast<u8>(text[start]) & 0xC0U) == 0x80U) {
                --start;
            }
            m_last = renderer::decodeUtf8(text, start);
        }
    }

    // The byte after the last character shown.
    [[nodiscard]] usize position() const noexcept { return m_position; }
    // The last character shown, 0 before the first.
    [[nodiscard]] u32 last() const noexcept { return m_last; }

    // Shows one more character.
    void advance() noexcept {
        if (!m_markup) {
            m_last = renderer::decodeUtf8(m_text, m_position);
            return;
        }
        MarkupPiece piece;
        while (m_reader.next(piece) && piece.kind != MarkupPiece::Kind::Character) {
        }
        remember(piece);
        MarkupReader ahead = m_reader;
        while (ahead.next(piece) && piece.kind != MarkupPiece::Kind::Character) {
            m_reader = ahead;
        }
        m_position = m_reader.position();
    }

private:
    void remember(const MarkupPiece& piece) noexcept {
        if (piece.kind == MarkupPiece::Kind::Character && piece.codepoint != 0) {
            m_last = piece.codepoint;
        }
    }

    std::string_view m_text;
    usize m_position;
    u32 m_last = 0;
    MarkupReader m_reader;
    bool m_markup;
};

} // namespace

void TypedText::show(std::string_view text) {
    fullText.assign(text);
    shown = 0;
    budget = 0.0F;
    dirty = true;
    announced = false;
}

void TypedText::skip() noexcept {
    if (shown < fullText.size()) {
        shown = fullText.size();
        dirty = true;
    }
}

bool TypedText::confirm() noexcept {
    if (finished()) {
        return true;
    }
    skip();
    return false;
}

void typedTextSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    auto& finished = context.resource<ecs::Events<TypedTextFinished>>();
    for (auto [entity, typed, text] : context.view<TypedText, Text>()) {
        if (!typed.finished()) {
            const f32 dt = typed.unscaled ? time.unscaledDeltaSeconds() : time.deltaSeconds();
            if (typed.charsPerSecond <= 0.0F) {
                typed.shown = typed.fullText.size();
                typed.dirty = true;
            } else {
                typed.budget += dt;
                const f32 perChar = 1.0F / typed.charsPerSecond;
                TypingCursor cursor(typed.fullText, typed.shown, text.markup);
                while (typed.shown < typed.fullText.size()) {
                    // The pause belongs to the character before the next one.
                    const f32 wait = perChar + (pauseAfter(cursor.last()) * typed.punctuationPause);
                    if (typed.budget < wait) {
                        break;
                    }
                    typed.budget -= wait;
                    cursor.advance();
                    typed.shown = cursor.position();
                    typed.dirty = true;
                }
            }
        }
        if (typed.dirty) {
            text.text.assign(typed.visibleText());
            typed.dirty = false;
        }
        if (typed.finished() && !typed.announced) {
            typed.announced = true;
            finished.send({.entity = entity});
        }
    }
}

} // namespace teserra::scene
