// Lantern Rush (#395): the engine's showcase game, an original survivors-like built only on the public API.
// Shades pour out of the dark toward the lantern bearer; the lantern fires bolts of light at the nearest one
// on its own. Banished shades leave sparks of XP; every level offers a choice of three upgrades. Survive as
// long as you can.
//
//   Enter (or Start)             begin on the title screen, resume, try again after the lantern goes out
//   WASD / arrows / left stick   move
//   1, 2, 3 (or X, A, B)         choose an upgrade on level-up
//   Esc (or Back, Start)         pause; Esc again (or on the title and game-over screens) quits
//   M                            mute or unmute the music
//   `                            the debug UI
//
//   teserra_lantern_rush                                  until Escape or close
//   teserra_lantern_rush --frames 600 --hidden-window     smoke run
//   teserra_lantern_rush --autoplay                       a demo: the bearer wanders, cannot die, has every
//                                                         weapon and picks its upgrades
//   teserra_lantern_rush --stress 3000                    keep 3,000 shades alive, invulnerable, without
//                                                         vsync, and log the frame time every 5 seconds
//                                                         (#396)
//
// Sprites, clips, tiles and sounds are files in assets/ (art.cpp, README.md); the rules are components and
// systems (gameplay.cpp) with their numbers in balance.hpp. Collision uses the grid broadphase's radius
// queries for aiming, hits, pickups and crowding.

#include <teserra/teserra.hpp>

#include "art.hpp"
#include "gameplay.hpp"

#include <charconv>
#include <string_view>

using namespace teserra::prelude;

namespace {

bool hasFlag(const teserra::engine::CommandLine& args, std::string_view flag) {
    for (int i = 1; i < args.argc; ++i) {
        if (std::string_view(args.argv[i]) == flag) {
            return true;
        }
    }
    return false;
}

// The number after --stress, or 0.
u32 stressArgument(const teserra::engine::CommandLine& args) {
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) == "--stress") {
            const std::string_view value = args.argv[i + 1];
            u32 count = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
            if (error == std::errc{} && end == value.data() + value.size()) {
                return count;
            }
            TESERRA_LOG_WARN(LogCategory::App, "--stress needs a number of shades, not '{}'", value);
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    const u32 stress = stressArgument({argc, argv});
    const bool autoplay = hasFlag({argc, argv}, "--autoplay");
    // A stress run measures the frame time, so it must not wait for the display.
    // Nearest filtering: the sprites are pixel art.
    App app{{.title = "Lantern Rush",
             .windowSize = {1280, 720},
             .vsync = stress == 0,
             .spritePass = {.filter = teserra::rhi::Filter::Nearest},
             .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    lantern::Art art;
    if (!lantern::loadArt(app, art)) {
        return 1; // the registry logged why
    }
    Scene& level = app.scenes().create("lantern-rush");
    lantern::buildArena(level, art, stress, autoplay);

    // Frame times for --stress: the mean over 5 seconds.
    f64 stressSeconds = 0.0;
    u32 stressFrames = 0;
    bool musicMuted = false;
    const int exitCode = app.run(
        level, {.update = [&](App& running, f32 dt) {
            const Input& input = running.input();
            World& world = level.world();
            lantern::GameState& state = world.resource<lantern::GameState>();
            const std::optional<u32> pad = input.firstGamepad();
            const auto pressed = [&](Key key, GamepadButton button) {
                return input.wasPressed(key) || (pad && input.wasPressed(*pad, button));
            };
            const bool confirm = pressed(Key::Enter, GamepadButton::Start);
            const bool back = pressed(Key::Escape, GamepadButton::Back);
            if (input.wasPressed(Key::M)) {
                musicMuted = !musicMuted;
                running.audio().setBusMuted(teserra::audio::Bus::Music, musicMuted);
            }
            using lantern::RoundPhase;
            switch (state.phase) {
                case RoundPhase::Title:
                case RoundPhase::Paused:
                    if (confirm) {
                        state.phase = RoundPhase::Playing;
                    } else if (back) {
                        running.quit();
                    }
                    break;
                case RoundPhase::Playing:
                    if (back || (pad && input.wasPressed(*pad, GamepadButton::Start))) {
                        state.phase = RoundPhase::Paused;
                    }
                    break;
                case RoundPhase::LevelUp:
                    if (autoplay) {
                        lantern::chooseUpgrade(world, state.level % state.offer.count);
                    } else if (pressed(Key::Digit1, GamepadButton::West)) {
                        lantern::chooseUpgrade(world, 0);
                    } else if (pressed(Key::Digit2, GamepadButton::South)) {
                        lantern::chooseUpgrade(world, 1);
                    } else if (pressed(Key::Digit3, GamepadButton::East)) {
                        lantern::chooseUpgrade(world, 2);
                    }
                    break;
                case RoundPhase::GameOver:
                    if (confirm) {
                        lantern::restart(world);
                    } else if (back) {
                        running.quit();
                    }
                    break;
            }
            if (stress > 0) {
                stressSeconds += dt;
                ++stressFrames;
                if (stressSeconds >= 5.0) {
                    TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush stress: {} shades, {:.2f} ms a frame",
                                     state.enemies, stressSeconds * 1000.0 / stressFrames);
                    stressSeconds = 0.0;
                    stressFrames = 0;
                }
            }
        }});
    log::flush();
    return exitCode;
}
