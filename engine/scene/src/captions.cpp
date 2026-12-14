#include <teserra/scene/captions.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

void CaptionQueue::setEnabled(bool enabled) noexcept {
    m_enabled = enabled;
    if (!enabled) {
        m_active.clear();
    }
}

void CaptionQueue::show(std::string_view text, std::string_view speaker, CaptionDirection direction,
                        f32 seconds) {
    if (!m_enabled || text.empty()) {
        return;
    }
    const f32 duration = std::max(seconds, 0.1F);
    for (Caption& shown : m_active) {
        if (shown.text == text && shown.speaker == speaker) {
            shown.direction = direction;
            shown.duration = duration;
            shown.remaining = duration;
            return;
        }
    }
    if (m_active.size() == kMaxActive) {
        m_active.erase(m_active.begin());
    }
    Caption caption;
    caption.text = std::string(text);
    caption.speaker = std::string(speaker);
    caption.direction = direction;
    caption.duration = duration;
    caption.remaining = duration;
    m_active.push_back(std::move(caption));
}

void CaptionQueue::update(f32 deltaSeconds) {
    for (Caption& caption : m_active) {
        caption.remaining -= std::max(deltaSeconds, 0.0F);
    }
    std::erase_if(m_active, [](const Caption& caption) { return caption.remaining <= 0.0F; });
}

CaptionDirection captionDirection(Vec2 listener, Vec2 source, Vec2 facing) noexcept {
    const Vec2 offset = source - listener;
    const f32 distance = std::sqrt((offset.x * offset.x) + (offset.y * offset.y));
    if (distance < 1.0e-4F) {
        return CaptionDirection::None;
    }
    f32 facingLength = std::sqrt((facing.x * facing.x) + (facing.y * facing.y));
    Vec2 forward = facing;
    if (facingLength < 1.0e-4F) {
        forward = {0.0F, 1.0F};
        facingLength = 1.0F;
    }
    forward /= facingLength;
    const f32 ahead = ((offset.x * forward.x) + (offset.y * forward.y)) / distance; // the cosine of the angle
    constexpr f32 kQuarterTurnCosine = 0.70710678F;                                 // 45 degrees
    if (ahead >= kQuarterTurnCosine) {
        return CaptionDirection::Front;
    }
    if (ahead <= -kQuarterTurnCosine) {
        return CaptionDirection::Behind;
    }
    // The cross product's sign says which side: positive is to the left of the facing (y up).
    const f32 side = (forward.x * offset.y) - (forward.y * offset.x);
    return side > 0.0F ? CaptionDirection::Left : CaptionDirection::Right;
}

void captionSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    CaptionQueue& queue = context.resource<CaptionQueue>();
    const bool wanted = context.resource<const AccessibilitySettings>().captions;
    if (queue.enabled() != wanted) {
        queue.setEnabled(wanted);
    }
    // Real time, so a caption does not stay on screen while the game is paused or slowed.
    queue.update(context.resource<const Time>().unscaledDeltaSeconds());
}

std::string formatCaption(const Caption& caption) {
    std::string line;
    switch (caption.direction) {
        case CaptionDirection::Left:
            line = "<- ";
            break;
        case CaptionDirection::Right:
            line = "-> ";
            break;
        case CaptionDirection::Front:
            line = "^ ";
            break;
        case CaptionDirection::Behind:
            line = "v ";
            break;
        case CaptionDirection::None:
            break;
    }
    if (!caption.speaker.empty()) {
        line += "[" + caption.speaker + "] ";
    }
    line += caption.text;
    return line;
}

} // namespace teserra::scene
