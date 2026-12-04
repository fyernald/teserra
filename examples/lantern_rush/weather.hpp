#pragma once

// The weather the Goblin Chiefs bring (#465): night, rain or wind over the island, each with a boon of its
// own for the bearer. Only the rules here; weather.cpp draws it.

#include <teserra/core/types.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace lantern {

enum class Weather : teserra::u8 {
    Clear,
    Night,
    Rain,
    Wind,
    Count,
};

struct WeatherSpec {
    std::string_view arrives; ///< what the banner calls it
    std::string_view boon;    ///< what it gives the bearer meanwhile
};

/// In the order of Weather.
inline constexpr std::array<WeatherSpec, static_cast<teserra::usize>(Weather::Count)> kWeathers{{
    {.arrives = "", .boon = ""},
    {.arrives = "Night falls", .boon = "Keen eyes: farther reach"},
    {.arrives = "A storm", .boon = "Storm call: lightning hits twice as hard"},
    {.arrives = "A gale", .boon = "Tailwind: faster feet and dashes"},
}};

namespace balance {

/// How long a weather stays at most while its chief lives, and after the chief falls.
inline constexpr teserra::f32 kWeatherSeconds = 75.0F;
inline constexpr teserra::f32 kWeatherTailSeconds = 8.0F;
/// The demo changes its weather this often, to show them all.
inline constexpr teserra::f32 kDemoWeatherSeconds = 30.0F;
inline constexpr teserra::f32 kWeatherFadeSeconds = 2.5F;
// The boons.
inline constexpr teserra::f32 kNightReach = 2.0F;       ///< pickups from this many times as far
inline constexpr teserra::f32 kNightArrows = 1.35F;     ///< arrows fly this many times as long
inline constexpr teserra::f32 kRainLightning = 2.0F;    ///< storm arrows and sky strikes
inline constexpr teserra::f32 kWindPace = 1.2F;         ///< the bearer's speed
inline constexpr teserra::f32 kWindDashRecovery = 2.0F; ///< the dash is ready this many times as soon

} // namespace balance

/// The weather after `last`, picked by `roll` in [0, 1): never the same twice in a row.
[[nodiscard]] constexpr Weather nextWeather(Weather last, teserra::f32 roll) {
    std::array<Weather, 3> others{};
    teserra::u32 count = 0;
    for (const Weather each : {Weather::Night, Weather::Rain, Weather::Wind}) {
        if (each != last) {
            others[count++] = each;
        }
    }
    const auto at = static_cast<teserra::u32>(roll * static_cast<teserra::f32>(count));
    return others[std::min(at, count - 1)];
}

/// What the sky does: which weather, for how long yet, and how far it has come over the island.
struct Sky {
    Weather now = Weather::Clear;
    teserra::f32 left = 0.0F;
    teserra::f32 shade = 0.0F; ///< 0 clear to 1 fully there; the looks follow it

    void start(Weather weather, teserra::f32 seconds) noexcept {
        now = weather;
        left = seconds;
        shade = 0.0F;
    }

    /// Passes `dt` seconds; with `chiefDown` the weather clears soon after.
    void tick(teserra::f32 dt, bool chiefDown) noexcept {
        if (now == Weather::Clear) {
            return;
        }
        if (chiefDown) {
            left = std::min(left, balance::kWeatherTailSeconds);
        }
        left -= dt;
        if (left <= 0.0F) {
            *this = Sky{};
            return;
        }
        // Rolls in, and thins out over its last seconds.
        shade = std::min(
            {1.0F, shade + (dt / balance::kWeatherFadeSeconds), left / balance::kWeatherFadeSeconds});
    }

    /// Whether `weather`'s boon holds.
    [[nodiscard]] bool is(Weather weather) const noexcept { return now == weather; }
};

} // namespace lantern
