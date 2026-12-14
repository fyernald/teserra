#include <teserra/scene/typed_text.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/time.hpp>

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
                u32 previous = 0;
                if (typed.shown > 0) {
                    // The character before the next one: the pause belongs to it.
                    usize start = typed.shown - 1;
                    while (start > 0 && (static_cast<u8>(typed.fullText[start]) & 0xC0U) == 0x80U) {
                        --start;
                    }
                    previous = renderer::decodeUtf8(typed.fullText, start);
                }
                while (typed.shown < typed.fullText.size()) {
                    const f32 wait =
                        perChar + (typed.shown > 0 ? pauseAfter(previous) * typed.punctuationPause : 0.0F);
                    if (typed.budget < wait) {
                        break;
                    }
                    typed.budget -= wait;
                    usize next = typed.shown;
                    previous = renderer::decodeUtf8(typed.fullText, next);
                    typed.shown = next;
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
