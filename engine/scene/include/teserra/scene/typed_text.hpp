#pragma once

// Text that types itself out (docs/architecture/ecs.md#dialogue, #682): a TypedText next to a Text shows the
// text a few characters at a time, the way a dialogue box does, and waits for the player's confirm. A press
// of confirm while it types shows the rest; a press once it is complete moves on.
//
//   level.add<Text>(box, Text{.font = font, .size = 24.0F});
//   level.add<TypedText>(box);
//   level.world().get<TypedText>(box).show(state.text);              // starts typing
//
//   if (confirmPressed && level.world().get<TypedText>(box).confirm()) {
//       runner.advance();                                          // it was complete: the next line
//   }
//   ctx.readEvents<TypedTextFinished>([&](const TypedTextFinished& done) { ... });
//
// The characters are Unicode code points, so a text in any script is cut at a whole character. With
// Text::markup the tags take no time and never show, not even half (text_markup.hpp). Needs the renderer
// (Text).

#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// A text that appears character by character in the Text of its entity.
struct TypedText { // NOLINT(bugprone-exception-escape): the implicit move of the string may allocate
    /// Characters (code points) a second; 0 or less shows the whole text at once.
    f32 charsPerSecond = 40.0F;
    /// Seconds to wait after a full stop, an exclamation or a question mark, and half that after a comma, a
    /// semicolon or a colon, so a sentence takes its breath. 0 types at an even pace.
    f32 punctuationPause = 0.2F;
    /// Types on real time instead of game time, so a dialogue goes on while the game is paused.
    bool unscaled = true;

    /// Sets the text and starts typing it from the first character.
    void show(std::string_view text);
    /// Shows the rest of the text now.
    void skip() noexcept;
    /// What a confirm button does: shows the rest of the text and returns false while it is still typing, and
    /// returns true when it is complete already, so the caller moves on to the next line.
    bool confirm() noexcept;
    /// Whether every character shows.
    [[nodiscard]] bool finished() const noexcept { return shown >= fullText.size(); }
    /// The whole text, including what does not show yet.
    [[nodiscard]] std::string_view text() const noexcept { return fullText; }
    /// The part that shows, with its tags when the Text has markup.
    [[nodiscard]] std::string_view visibleText() const noexcept {
        return std::string_view(fullText).substr(0, shown);
    }

    /// For the system (use show() and skip(), not these): the whole text,
    std::string fullText{};
    /// the bytes of it that show,
    usize shown = 0;
    /// seconds saved up for the next character,
    f32 budget = 0.0F;
    /// whether the Text still has to be set to `visibleText()`,
    bool dirty = true;
    /// and whether TypedTextFinished went out for this text.
    bool announced = false;
};

/// Sent when the last character of a TypedText shows, once for each text, also after skip().
struct TypedTextFinished {
    /// The entity whose text is complete.
    ecs::Entity entity{};
};

/// The name of the system that types.
inline constexpr std::string_view kTypedTextSystemName = "teserra.typed_text";

/// Types every TypedText on the scene's time and sets its Text. Registered by Scene in Update.
void typedTextSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::TypedText, "TypedText");

// What a scene file saves of a TypedText: the pace, not the text being typed or how far it got.
TESERRA_FIELDS(teserra::scene::TypedText, charsPerSecond, punctuationPause, unscaled);
