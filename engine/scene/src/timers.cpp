#include <teserra/scene/timers.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>

namespace teserra::scene {

namespace {

// A repeating timer that a long frame overran sends one event per period, up to this many (a game stopped for
// a minute does not send thousands).
constexpr u32 kMaxPeriodsPerFrame = 64;

} // namespace

Timer* Timers::find(u32 id) noexcept {
    const auto found = std::find_if(begin(), end(), [id](const Timer& timer) { return timer.id == id; });
    return found != end() ? &*found : nullptr;
}

const Timer* Timers::find(u32 id) const noexcept {
    const auto found = std::find_if(begin(), end(), [id](const Timer& timer) { return timer.id == id; });
    return found != end() ? &*found : nullptr;
}

bool Timers::start(u32 id, f32 seconds, TimerOptions options) noexcept {
    Timer* timer = find(id);
    if (timer == nullptr) {
        if (m_count == kMaxTimers) {
            return false;
        }
        timer = &m_timers[m_count++];
    }
    *timer = {.id = id,
              .duration = seconds,
              .remaining = seconds,
              .repeat = options.repeat,
              .unscaled = options.unscaled,
              .paused = false};
    return true;
}

void Timers::stop(u32 id) noexcept {
    if (const Timer* timer = find(id)) {
        removeAt(static_cast<usize>(timer - begin()));
    }
}

void Timers::pause(u32 id, bool paused) noexcept {
    if (Timer* timer = find(id)) {
        timer->paused = paused;
    }
}

f32 Timers::progress(u32 id) const noexcept {
    const Timer* timer = find(id);
    if (timer == nullptr || !(timer->duration > 0.0F)) {
        return 0.0F;
    }
    return std::clamp(1.0F - (timer->remaining / timer->duration), 0.0F, 1.0F);
}

void Timers::removeAt(usize index) noexcept {
    if (index >= m_count) {
        return;
    }
    for (usize next = index + 1; next < m_count; ++next) {
        m_timers[next - 1] = m_timers[next];
    }
    --m_count;
}

void timerSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    const f32 dt = time.deltaSeconds();
    const f32 realDt = time.unscaledDeltaSeconds();
    auto& finished = context.resource<ecs::Events<TimerFinished>>();
    for (auto [entity, timers] : context.view<Timers>()) {
        usize index = 0;
        while (index < timers.count()) {
            Timer& timer = *(timers.begin() + index);
            if (timer.paused) {
                ++index;
                continue;
            }
            timer.remaining -= timer.unscaled ? realDt : dt;
            if (timer.remaining > 0.0F) {
                ++index;
                continue;
            }
            const u32 id = timer.id;
            if (!timer.repeat || !(timer.duration > 0.0F)) {
                timers.removeAt(index); // `timer` refers to the next one now: do not advance
                finished.send({.entity = entity, .id = id});
                continue;
            }
            // Every period that has run out, and what the last one overran by.
            u32 periods = 0;
            while (timer.remaining <= 0.0F && periods < kMaxPeriodsPerFrame) {
                timer.remaining += timer.duration;
                finished.send({.entity = entity, .id = id});
                ++periods;
            }
            if (timer.remaining <= 0.0F) {
                timer.remaining = timer.duration; // capped: start the next period whole
            }
            ++index;
        }
    }
}

} // namespace teserra::scene
