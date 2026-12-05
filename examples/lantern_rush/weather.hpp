#pragma once

// The weather the Goblin Chiefs bring (#465): night, rain or wind over the island, each with a boon of its
// own for the bearer. Only the rules here; weather.cpp draws it.

#include <teserra/core/math.hpp>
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
/// The lantern's radius at the start of a round, in world units, and what each time farther reach adds.
inline constexpr teserra::f32 kLanternRadius = 6.5F;
inline constexpr teserra::f32 kLanternGrowth = 0.5F;

} // namespace balance

/// The lantern's radius when pickups are gathered from `reach` times as far as at the start (#436): Long
/// reach widens the light too.
[[nodiscard]] constexpr teserra::f32 lanternRadius(teserra::f32 reach) {
    return balance::kLanternRadius + (balance::kLanternGrowth * std::max(reach - 1.0F, 0.0F));
}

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

/// How the island looks under a weather at its fullest: the color grade over the world (the HUD is not
/// graded) and how much the fog covers at most.
struct SkyLook {
    teserra::f32 saturation = 1.0F;
    teserra::f32 contrast = 1.0F;
    teserra::Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    teserra::f32 fog = 0.0F;
};

/// In the order of Weather.
inline constexpr std::array<SkyLook, static_cast<teserra::usize>(Weather::Count)> kLooks{{
    // Clear: a warm, rich day under a thin mist.
    {.saturation = 1.07F,
     .contrast = 1.05F,
     .tint = {.r = 1.03F, .g = 1.0F, .b = 0.95F, .a = 1.0F},
     .fog = 0.13F},
    // Moonlight.
    {.saturation = 0.8F,
     .contrast = 1.04F,
     .tint = {.r = 0.9F, .g = 0.97F, .b = 1.1F, .a = 1.0F},
     .fog = 0.16F},
    // Cold and grey, the mist at its thickest.
    {.saturation = 0.55F,
     .contrast = 1.0F,
     .tint = {.r = 0.88F, .g = 0.96F, .b = 1.08F, .a = 1.0F},
     .fog = 0.26F},
    // Dust.
    {.saturation = 0.85F,
     .contrast = 1.02F,
     .tint = {.r = 1.08F, .g = 1.0F, .b = 0.84F, .a = 1.0F},
     .fog = 0.19F},
}};

/// How far the plants bend, in texels of their art: to either side in the breeze, and downwind in a gale.
struct Sway {
    teserra::f32 calm = 0.0F;
    teserra::f32 gale = 0.0F;
};

[[nodiscard]] constexpr Sway swayUnder(Weather weather, teserra::f32 shade) {
    return {.calm = 1.4F + (weather == Weather::Rain ? 0.8F * shade : 0.0F),
            .gale = weather == Weather::Wind ? 4.0F * shade : 0.0F};
}

/// The darkest a cloud's shadow gets: only the clear day has clouds to see.
[[nodiscard]] constexpr teserra::f32 cloudsUnder(teserra::f32 shade) {
    return 0.2F * std::max(0.0F, 1.0F - shade);
}

/// The look `shade` of the way from a clear day to `weather` (Sky::shade).
[[nodiscard]] constexpr SkyLook lookUnder(Weather weather, teserra::f32 shade) {
    const SkyLook& clear = kLooks[0];
    const SkyLook& full = kLooks[static_cast<teserra::usize>(weather)];
    const auto toward = [shade](teserra::f32 from, teserra::f32 to) { return from + ((to - from) * shade); };
    return {.saturation = toward(clear.saturation, full.saturation),
            .contrast = toward(clear.contrast, full.contrast),
            .tint = {.r = toward(clear.tint.r, full.tint.r),
                     .g = toward(clear.tint.g, full.tint.g),
                     .b = toward(clear.tint.b, full.tint.b),
                     .a = 1.0F},
            .fog = toward(clear.fog, full.fog)};
}

} // namespace lantern
