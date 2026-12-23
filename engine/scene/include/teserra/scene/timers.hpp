#pragma once

// Timers and cooldowns (docs/architecture/ecs.md#timers, #639): "after two seconds do this", "every half
// second do that", a weapon that is ready again after a cooldown. A Timers component keeps a few numbered
// timers on its entity, so they end with it, and one system counts them down on the scene's Time and sends
// a TimerFinished event for each that runs out.
//
//   scene.add<Timers>(bomb);
//   scene.world().get<Timers>(bomb).start(kFuse, 2.0F);                    // once, after 2 seconds
//   scene.world().get<Timers>(bomb).start(kBlink, 0.25F, {.repeat = true});  // every 0.25 seconds
//
//   ctx.readEvents<TimerFinished>([&](const TimerFinished& timer) { if (timer.id == kFuse)
//   explode(timer.entity); });

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// How a timer counts and ends.
struct TimerOptions {
    /// Starts over when it runs out, keeping what it overran by, and sends an event for every period.
    bool repeat = false;
    /// Counts real time (Time::unscaledDeltaSeconds()) instead of game time, so a timer of a menu or a screen
    /// effect goes on while the game is paused or frozen.
    bool unscaled = false;
};

/// One timer of a Timers component.
struct Timer {
    /// What the game calls it; one timer of a component has each id.
    u32 id = 0;
    /// Seconds of a period.
    f32 duration = 0.0F;
    /// Seconds until it runs out.
    f32 remaining = 0.0F;
    /// Whether it starts over when it runs out.
    bool repeat = false;
    /// Whether it counts real time instead of game time.
    bool unscaled = false;
    /// Whether it is held where it is.
    bool paused = false;
};

/// Up to kMaxTimers timers on an entity, which timerSystem() counts down. Ids are the game's own numbers (an
/// enum is fine).
class Timers {
public:
    /// How many timers an entity can have at once.
    static constexpr usize kMaxTimers = 8;

    /// Starts the timer `id` for `seconds`, or starts it over (and unpauses it) if it runs already. Returns
    /// false, changing nothing, when kMaxTimers others run. A `seconds` of 0 or less runs out at the next
    /// update.
    bool start(u32 id, f32 seconds, TimerOptions options = {}) noexcept;
    /// Stops the timer `id` without an event; nothing if it does not run.
    void stop(u32 id) noexcept;
    /// Holds a running timer where it is, or lets it go on.
    void pause(u32 id, bool paused = true) noexcept;
    /// Whether the timer `id` runs.
    [[nodiscard]] bool running(u32 id) const noexcept { return find(id) != nullptr; }
    /// Seconds until the timer `id` runs out; 0 if it does not run.
    [[nodiscard]] f32 remaining(u32 id) const noexcept {
        const Timer* timer = find(id);
        return timer != nullptr ? timer->remaining : 0.0F;
    }
    /// How far into its period the timer `id` is, 0 to 1; 0 if it does not run.
    [[nodiscard]] f32 progress(u32 id) const noexcept;
    /// How many timers run.
    [[nodiscard]] usize count() const noexcept { return m_count; }

    /// For the system: the timers in use, in the order they were started.
    [[nodiscard]] Timer* begin() noexcept { return m_timers.data(); }
    /// One past the last timer in use.
    [[nodiscard]] Timer* end() noexcept { return m_timers.data() + m_count; }
    /// The first timer in use, for reading.
    [[nodiscard]] const Timer* begin() const noexcept { return m_timers.data(); }
    /// One past the last timer in use, for reading.
    [[nodiscard]] const Timer* end() const noexcept { return m_timers.data() + m_count; }
    /// Removes the timer at `index` of the in-use ones, keeping the order of the others.
    void removeAt(usize index) noexcept;

private:
    [[nodiscard]] Timer* find(u32 id) noexcept;
    [[nodiscard]] const Timer* find(u32 id) const noexcept;

    std::array<Timer, kMaxTimers> m_timers{};
    usize m_count = 0;
};

/// Sent when a timer runs out, once for a one-shot timer and once per period for a repeating one (a long
/// frame that spans several periods sends several).
struct TimerFinished {
    /// The entity whose timer ran out.
    ecs::Entity entity{};
    /// The timer's id.
    u32 id = 0;
};

/// "Ready again after N seconds" as a plain value, for a weapon, a dash or an ability: not an ECS component
/// and not part of Timers, so it costs nothing where a game has hundreds.
struct Cooldown {
    /// Seconds from trigger() to ready.
    f32 duration = 1.0F;
    /// Seconds until it is ready; 0 when it is.
    f32 remaining = 0.0F;

    /// Whether it can be triggered.
    [[nodiscard]] bool ready() const noexcept { return remaining <= 0.0F; }
    /// Starts the cooldown if it is ready, and says whether it did.
    bool trigger() noexcept {
        if (!ready()) {
            return false;
        }
        remaining = duration;
        return true;
    }
    /// Counts `seconds` down; call it every frame with the delta of the time it follows.
    void update(f32 seconds) noexcept { remaining = std::max(remaining - seconds, 0.0F); }
    /// Ready now.
    void reset() noexcept { remaining = 0.0F; }
    /// How far through the cooldown, 0 just triggered to 1 ready.
    [[nodiscard]] f32 progress() const noexcept {
        return duration > 0.0F ? std::clamp(1.0F - (remaining / duration), 0.0F, 1.0F) : 1.0F;
    }
};

/// The name the timer system is registered under, to order a game's systems around it.
inline constexpr std::string_view kTimerSystemName = "teserra.timers";

/// Counts down every Timers on the scene's Time and sends the TimerFinished events. Registered by Scene in
/// Update, first, so a game's own Update systems see this frame's events.
void timerSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Timers, "Timers");
