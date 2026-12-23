#pragma once

// Captions (docs/architecture/ecs.md#captions, #722, part of #610): what is heard, written, for players who
// cannot hear or play with the sound off. The engine keeps the data and the timing in a CaptionQueue and a
// game's UI draws it, since where and how captions look is a style choice. A game, a dialogue runner or an
// audio system calls show() when a sound or a line starts:
//
//   queue.show("Footsteps", "", captionDirection(listener, source, facing), 1.5F);
//   queue.show("Welcome, Ada.", "Elder", CaptionDirection::None, 3.0F);
//   for (const Caption& caption : queue.active()) { draw(formatCaption(caption)); }   // "<- Footsteps"
//
// show() does nothing while AccessibilitySettings::captions is off, so a game calls it unconditionally.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Where a sound comes from, relative to the listener.
enum class CaptionDirection : u8 {
    None,
    Left,
    Right,
    Front,
    Behind
};

/// A caption that shows: what is said or heard, who said it and how long it stays.
struct Caption {
    /// What is shown.
    std::string text{};
    /// Who speaks, for a line of speech; empty for a sound.
    std::string speaker{};
    /// Where the sound came from, relative to the listener.
    CaptionDirection direction = CaptionDirection::None;
    /// Seconds it shows for in all, and how many are left.
    f32 duration = 2.0F;
    /// Seconds left.
    f32 remaining = 2.0F;
};

/// The captions that show now, a resource of every scene.
class CaptionQueue {
public:
    /// The most captions that show at once; a new one beyond it pushes the oldest out.
    static constexpr usize kMaxActive = 4;

    /// Shows a caption for `seconds`. The same text from the same speaker that is showing already starts its
    /// time over instead of stacking. Nothing while captions are off (setEnabled(false), the default).
    void show(std::string_view text, std::string_view speaker, CaptionDirection direction, f32 seconds);
    /// Counts the time of every caption and removes the ones whose time ran out.
    void update(f32 deltaSeconds);
    /// Removes every caption.
    void clear() noexcept { m_active.clear(); }

    /// Turns captions on or off; turning them off removes the ones that show.
    void setEnabled(bool enabled) noexcept;
    /// Whether captions are on.
    [[nodiscard]] bool enabled() const noexcept { return m_enabled; }
    /// The captions that show, the oldest first.
    [[nodiscard]] const std::vector<Caption>& active() const noexcept { return m_active; }

private:
    std::vector<Caption> m_active;
    bool m_enabled = false;
};

/// Where `source` is relative to a listener at `listener` that faces `facing` (a direction in the plane, y
/// up; a zero direction faces +y): Front within 45 degrees of it, Behind within 45 degrees of the opposite,
/// otherwise Left or Right. A source at the listener's own place is None.
[[nodiscard]] CaptionDirection captionDirection(Vec2 listener, Vec2 source,
                                                Vec2 facing = {0.0F, 1.0F}) noexcept;

/// The caption as one line: `[speaker] text`, with an arrow before a sound that has a side (`<-` left, `->`
/// right,
/// `^` front, `v` behind).
[[nodiscard]] std::string formatCaption(const Caption& caption);

/// The name the caption system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCaptionSystemName = "teserra.captions";

/// Follows AccessibilitySettings::captions and counts the time of the captions on the scene's game time.
/// Registered by Scene in PreUpdate.
void captionSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CaptionQueue, "CaptionQueue");
