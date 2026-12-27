// Lantern Rush (#395): the engine's showcase game, an original survivors-like built only on the public API.
// Goblins come for an archer on an island, around its ponds, cliffs and woods; the archer shoots the nearest
// one on its own. Fallen goblins drop gold (XP); every level offers a choice of three upgrades. Survive as
// long as you can.
//
//   mouse, arrows, d-pad         menus: click, or move the focus and press Enter (gamepad A)
//   WASD / arrows / left stick   move; or hold the left mouse button to walk toward the cursor
//   Space, right click, A        dash (#471)
//   1, 2, 3                      choose a card: a relic as the round starts (#499), upgrades, items
//   Tab, Y (held), the Map button  the island's map (#495)
//   middle drag; Q, RB (held)    draw a trail wall; or lay one where the bearer walks (#496)
//   Esc (or Back, Start)         pause and resume; Esc on the title and game-over screens quits
//   M                            mute or unmute
//   `                            the debug UI
//
//   teserra_lantern_rush                                  until Escape or close
//   teserra_lantern_rush --frames 600 --hidden-window     smoke run
//   teserra_lantern_rush --autoplay                       a demo: the archer wanders, cannot die, has every
//                                                         weapon and picks its upgrades
//   teserra_lantern_rush --autoplay --seconds 600         the demo, quitting after that much play
//   teserra_lantern_rush --stress 3000                    keep 3,000 goblins alive, invulnerable, without
//                                                         vsync, and log the frame time every 5 seconds
//                                                         (#396)
//   teserra_lantern_rush --stress 600 --weather rain      the same under night, rain or wind (#465)
//
// Sprites, clips, the island's map and sounds are files in assets/ (art.cpp, README.md); the rules are
// components and systems (gameplay.cpp) with their numbers in balance.hpp. Collision uses the grid
// broadphase's radius queries for aiming, hits, pickups and keeping apart; goblins find their way with a flow
// field over the map (arena.cpp).

#include <teserra/teserra.hpp>

#include "art.hpp"
#include "deals.hpp"
#include "gameplay.hpp"
#include "hud.hpp"
#include "pools.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <vector>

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

// The word after `flag`, or nothing.
std::string_view textArgument(const teserra::engine::CommandLine& args, std::string_view flag) {
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) == flag) {
            return args.argv[i + 1];
        }
    }
    return {};
}

// The number after `flag`, or 0.
u32 numberArgument(const teserra::engine::CommandLine& args, std::string_view flag) {
    for (int i = 1; i + 1 < args.argc; ++i) {
        if (std::string_view(args.argv[i]) == flag) {
            const std::string_view value = args.argv[i + 1];
            u32 count = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
            if (error == std::errc{} && end == value.data() + value.size()) {
                return count;
            }
            TESERRA_LOG_WARN(LogCategory::App, "{} needs a number, not '{}'", flag, value);
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    const u32 stress = numberArgument({argc, argv}, "--stress");
    const u32 seconds = numberArgument({argc, argv}, "--seconds");
    const bool autoplay = hasFlag({argc, argv}, "--autoplay");
    // A stress run measures the frame time, so it must not wait for the display.
    // Nearest filtering: the sprites are pixel art.
    App app{{.title = "Lantern Rush",
             .windowSize = {1280, 720},
             .vsync = stress == 0,
             .spritePass = {.filter = teserra::rhi::Filter::Nearest},
             // The player's progress and settings (#443). A demo and a stress run never touch them.
             .userDataName = (stress == 0 && !autoplay) ? "LanternRush" : "",
             .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    lantern::Art art;
    if (!lantern::loadArt(app, art)) {
        return 1; // the registry logged why
    }
    Scene& level = app.scenes().create("lantern-rush");
    // Texts without a font of their own draw with this one; the App adds its default only where none is set.
    level.world().insertResource<teserra::scene::DefaultFont>(teserra::scene::DefaultFont{.font = art.font});
    if (!lantern::buildArena(level, art, stress, autoplay)) {
        return 1;
    }
    constexpr std::array<std::string_view, 3> kWeatherNames{"night", "rain", "wind"};
    const std::string_view weather = textArgument({argc, argv}, "--weather");
    for (usize i = 0; i < kWeatherNames.size(); ++i) {
        if (weather == kWeatherNames[i]) {
            level.world().resource<lantern::GameState>().forcedWeather = static_cast<lantern::Weather>(i + 1);
        }
    }
    lantern::buildHud(level, art);
    if (!lantern::buildMapView(app, level, art)) {
        return 1;
    }

    // What the player keeps (#443): read once, written when it changes. A missing or corrupt file is the
    // defaults (the corrupt one is kept as progress.json.bad).
    const bool saving = stress == 0 && !autoplay;
    const SaveData save{app.mounts(), "user://progress.json"};
    lantern::Progress kept;
    if (saving) {
        const SaveLoad loaded = save.load();
        if (loaded.status == SaveStatus::Loaded && loaded.document) {
            kept = lantern::readProgress(loaded.document->root(), loaded.version);
        }
    }
    {
        World& world = level.world();
        lantern::GameState& state = world.resource<lantern::GameState>();
        state.musicVolume = kept.musicVolume;
        state.effectsVolume = kept.effectsVolume;
        state.muted = kept.muted;
        state.fog = kept.fog;
        // --fullscreen has opened the window already: the saved setting must not take it back.
        state.fullscreen = kept.fullscreen || app.window().mode() != teserra::platform::WindowMode::Windowed;
        world.insertResource<lantern::Progress>(kept);
        lantern::showSettings(world);
        lantern::applyProgress(world);
    }
    const auto writeProgress = [&](lantern::Progress& progress) {
        progress.dirty = false;
        const teserra::Result<void> written = save.save(
            lantern::kProgressVersion, [&](JsonWriter& json) { lantern::writeProgress(json, progress); });
        if (!written) {
            TESERRA_LOG_WARN(LogCategory::App, "Cannot save the progress: {}", written.error());
        }
    };

    // Frame times for --stress: the mean over 5 seconds.
    f64 stressSeconds = 0.0;
    u32 stressFrames = 0;
    // The demo's frame times in play, for its report.
    std::vector<f32> frameMs;
    // The buses follow the menus' settings.
    const auto applyVolumes = [](App& running, const lantern::GameState& state) {
        const f32 on = state.muted ? 0.0F : 1.0F;
        running.audio().setBusVolume(teserra::audio::Bus::Music, state.musicVolume * on);
        running.audio().setBusVolume(teserra::audio::Bus::Effects, state.effectsVolume * on);
    };
    applyVolumes(app, level.world().resource<lantern::GameState>());
    const int exitCode = app.run(
        level, {.update = [&](App& running, f32 dt) {
            const Input& input = running.input();
            World& world = level.world();
            lantern::buildPools(world);
            lantern::GameState& state = world.resource<lantern::GameState>();
            lantern::MenuRequests requests = world.resource<lantern::MenuRequests>();
            world.resource<lantern::MenuRequests>() = {};
            lantern::Progress& progress = world.resource<lantern::Progress>();
            const std::optional<u32> pad = input.firstGamepad();
            const auto pressed = [&](Key key, GamepadButton button) {
                return input.wasPressed(key) || (pad && input.wasPressed(*pad, button));
            };
            const bool back = pressed(Key::Escape, GamepadButton::Back);
            const bool start = pad && input.wasPressed(*pad, GamepadButton::Start);
            if (input.wasPressed(Key::M)) {
                state.muted = !state.muted;
                requests.volumesChanged = true;
            }
            // F11 and the settings' button switch the window; the setting is saved with the others (#615).
            if (input.wasPressed(Key::F11)) {
                state.fullscreen = !state.fullscreen;
            }
            const bool windowFills = running.window().mode() != teserra::platform::WindowMode::Windowed;
            if (state.fullscreen != windowFills) {
                running.window().setMode(state.fullscreen ? teserra::platform::WindowMode::Fullscreen
                                                          : teserra::platform::WindowMode::Windowed);
            }
            using lantern::RoundPhase;
            // A chief's entrance (#511) is over at a key, a click or a button; the demo does not wait.
            if (state.phase == RoundPhase::Entrance &&
                (autoplay || back || start || pressed(Key::Space, GamepadButton::South) ||
                 input.wasPressed(Key::Enter) || input.wasPressed(teserra::platform::MouseButton::Left))) {
                state.entranceSeconds = lantern::balance::kEntranceSeconds;
            }
            // Esc, Back and Start; the menus' buttons come as requests.
            if ((back || start) && state.phase != RoundPhase::Entrance && !lantern::closeSettings(world)) {
                if (state.phase == RoundPhase::Playing) {
                    state.phase = RoundPhase::Paused;
                } else if (state.phase == RoundPhase::Paused) {
                    state.phase = RoundPhase::Playing;
                } else if (state.phase == RoundPhase::Title && start) {
                    requests.play = true;
                } else if (state.phase == RoundPhase::GameOver && start) {
                    requests.retry = true;
                } else if (back && state.phase != RoundPhase::LevelUp) {
                    requests.quit = true;
                }
            }
            if (state.phase == RoundPhase::LevelUp) {
                if (autoplay) {
                    if (lantern::cardsReady(world)) {
                        // The demo rerolls now and then, to show it.
                        if (state.offerSerial % 4 == 3 && state.rerollsLeft > 0 &&
                            lantern::canReroll(state) && state.deal != lantern::Deal::Chest) {
                            requests.reroll = true;
                        } else {
                            lantern::pickCard(world, lantern::demoPick(state));
                        }
                    }
                } else if (input.wasPressed(Key::Digit1)) {
                    lantern::pickCard(world, 0);
                } else if (input.wasPressed(Key::Digit2)) {
                    lantern::pickCard(world, 1);
                } else if (input.wasPressed(Key::Digit3)) {
                    lantern::pickCard(world, 2);
                } else if (pressed(Key::R, GamepadButton::West)) {
                    requests.reroll = true;
                }
            }
            if (requests.choose) {
                lantern::chooseCard(world, *requests.choose);
            }
            if (requests.reroll && lantern::cardsReady(world)) {
                lantern::rerollCards(world);
            }
            if (requests.play && state.phase == RoundPhase::Title) {
                // A fresh round, with what the shop sold since the last one.
                lantern::restart(world);
                state.phase = RoundPhase::Playing;
            }
            if (requests.resume && state.phase == RoundPhase::Paused) {
                state.phase = RoundPhase::Playing;
            }
            if (requests.pause && state.phase == RoundPhase::Playing) {
                state.phase = RoundPhase::Paused;
            }
            if (requests.retry || requests.title) {
                lantern::scoreRound(world);
                lantern::restart(world);
                state.phase = requests.title ? RoundPhase::Title : RoundPhase::Playing;
            }
            if (requests.volumesChanged) {
                applyVolumes(running, state);
            }
            if (state.phase == RoundPhase::GameOver) {
                lantern::scoreRound(world);
            }
            if (requests.quit || (seconds > 0 && state.seconds >= static_cast<f32>(seconds))) {
                lantern::scoreRound(world);
                running.quit();
            }
            // The menus' settings are kept with the rest.
            if (state.musicVolume != progress.musicVolume || state.effectsVolume != progress.effectsVolume ||
                state.muted != progress.muted || state.fog != progress.fog ||
                state.fullscreen != progress.fullscreen) {
                progress.musicVolume = state.musicVolume;
                progress.effectsVolume = state.effectsVolume;
                progress.muted = state.muted;
                progress.fog = state.fog;
                progress.fullscreen = state.fullscreen;
                progress.dirty = true;
            }
            if (saving && progress.dirty) {
                writeProgress(progress);
            }
            if (autoplay && state.seconds > 0.0F) {
                frameMs.push_back(dt * 1000.0F);
            }
            if (stress > 0 && state.phase != RoundPhase::Loading) {
                stressSeconds += dt;
                ++stressFrames;
                if (stressSeconds >= 5.0) {
                    TESERRA_LOG_INFO(LogCategory::App,
                                     "Lantern Rush stress: {} goblins, {} blobs, {:.2f} ms a frame",
                                     state.enemies, state.spits, stressSeconds * 1000.0 / stressFrames);
                    stressSeconds = 0.0;
                    stressFrames = 0;
                }
            }
        }});
    // A window closed in the middle of a round still counts it.
    lantern::scoreRound(level.world());
    if (lantern::Progress& progress = level.world().resource<lantern::Progress>(); saving && progress.dirty) {
        writeProgress(progress);
    }
    if (autoplay) {
        const lantern::GameState& state = level.world().resource<lantern::GameState>();
        TESERRA_LOG_INFO(LogCategory::App,
                         "Lantern Rush demo: {:.0f} s played, level {}, {} goblins alive, {} fallen, "
                         "{} dashes, {} times one stood in a wall",
                         state.seconds, state.level, state.enemies, state.kills, state.dashes, state.inWalls);
        TESERRA_LOG_INFO(LogCategory::App,
                         "Lantern Rush demo: {} barrels burst, {} blessings, {} sheep meals",
                         state.barrelsBlown, state.blessings, state.sheepGifts);
        const lantern::Pools& pools = level.world().resource<lantern::Pools>();
        const usize strays = pools.ready() ? pools.strays(level.world()) : 0;
        TESERRA_LOG_INFO(LogCategory::App, "Lantern Rush demo: {} pooled entities made or destroyed in play",
                         strays);
        TESERRA_ASSERT(strays == 0, "a pooled entity was made or destroyed while a round ran");
        if (!frameMs.empty()) {
            std::ranges::sort(frameMs);
            const auto at = [&](f64 share) {
                return frameMs[static_cast<usize>(share * static_cast<f64>(frameMs.size() - 1))];
            };
            TESERRA_LOG_INFO(LogCategory::App,
                             "Lantern Rush demo: {} frames, median {:.2f} ms, 99th percentile {:.2f} ms, "
                             "worst {:.2f} ms",
                             frameMs.size(), at(0.5), at(0.99), frameMs.back());
        }
    }
    log::flush();
    return exitCode;
}
