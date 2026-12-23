// Input actions (#583, #621, docs/architecture/platform-abstraction.md): a hero moved and a hit made only
// through named actions, so the keyboard and a gamepad work through one code path; a rebind screen (Tab) that
// asks for the next key, button or stick push of the player and keeps the choice through user://; a
// rumble of the gamepad's motors with every hit; and a hint that names the key or the button of the device
// used last, as it is printed on that gamepad ("Cross" on a PlayStation one).
//
//   WASD, arrows, left stick   move ("move")
//   Space, South, left click   hit ("hit"): shakes the screen and rumbles a gamepad (not on Linux yet)
//   Shift, right bumper        run ("run", held)
//   Tab or Start               the rebind screen: Up and Down choose an action, Enter rebinds it (press the
//   new
//                              key or button), R puts its defaults back, Tab leaves
//   Esc                        quit
//
//   teserra_input_actions                              until Escape or close
//   teserra_input_actions --autoplay --frames 150      smoke run: hits, rebinds and resets by itself, saves
//   nothing

#include <teserra/engine/input_bindings.hpp>
#include <teserra/teserra.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra::prelude;
using teserra::scene::CameraShake;

namespace {

constexpr std::string_view kBindingsFile = "user://input.json";

// The game's actions, by name.
struct Actions {
    ActionId move;
    ActionId hit;
    ActionId run;
    ActionId menu;
};

Actions defineActions(InputActions& actions) {
    return {
        .move = actions.addAxis2D("move", {Axis2DKeys{Key::W, Key::S, Key::A, Key::D},
                                           Axis2DKeys{Key::Up, Key::Down, Key::Left, Key::Right},
                                           GamepadStick::Left}),
        .hit = actions.addButton("hit", {Key::Space, MouseButton::Left, GamepadButton::South}),
        .run = actions.addButton("run", {Key::LeftShift, GamepadButton::RightBumper}),
        .menu = actions.addButton("menu", {Key::Tab, GamepadButton::Start}),
    };
}

// The state of the demo.
struct Demo {
    Actions actions{};
    Entity camera{};
    Entity hero{};
    Entity hud{};
    Entity rebind{};
    bool autoplay = false;
    bool menuOpen = false;
    // The rebind screen: the actions the player may rebind (buttons), the chosen row, and whether the next
    // input is the new source.
    std::vector<ActionId> rows;
    usize chosen = 0;
    bool waiting = false;
    u32 hits = 0;
    f32 flash = 0.0F; // seconds of the hero's red after a hit
    u32 frame = 0;
};

std::string sourcesOf(const InputActions& actions, ActionId id) {
    std::string text;
    for (const ActionSource& source : actions.definition(id).buttons) {
        text += text.empty() ? "" : ", ";
        text += teserra::platform::describe(source);
    }
    return text.empty() ? "(none)" : text;
}

std::string rebindScreen(const Demo& demo, const InputActions& actions) {
    std::string text = "Rebind (Up and Down choose, Enter rebinds, R resets, Tab leaves)\n\n";
    for (usize index = 0; index < demo.rows.size(); ++index) {
        const ActionId id = demo.rows[index];
        const bool chosen = index == demo.chosen;
        text += std::format("{} {:<6} {}{}\n", chosen ? '>' : ' ', actions.definition(id).name,
                            chosen && demo.waiting ? "press a key or a button..." : sourcesOf(actions, id),
                            actions.isDefault(id) ? "" : "   (changed)");
    }
    return text;
}

void rumbleHit(App& app) {
    if (const std::optional<u32> pad = app.input().firstGamepad(); pad) {
        static_cast<void>(app.platform().rumble(*pad, {.low = 0.9F, .high = 0.5F, .seconds = 0.25F}));
    }
}

// The rebind screen's input, with raw keys: the actions are what is being changed.
void updateMenu(App& app, Demo& demo) {
    InputActions& actions = app.actions();
    const Input& input = app.input();
    if (demo.waiting) {
        if (const std::optional<ActionSource> source = teserra::platform::captureSource(input); source) {
            const ActionId id = demo.rows[demo.chosen];
            actions.clear(id);
            actions.bind(id, *source);
            demo.waiting = false;
        }
        return;
    }
    if (input.wasPressed(Key::Up) && demo.chosen > 0) {
        --demo.chosen;
    }
    if (input.wasPressed(Key::Down) && demo.chosen + 1 < demo.rows.size()) {
        ++demo.chosen;
    }
    if (input.wasPressed(Key::Enter)) {
        demo.waiting = true;
    }
    if (input.wasPressed(Key::R)) {
        actions.resetToDefaults(demo.rows[demo.chosen]);
    }
}

// The autoplay does what a player would: hits, opens the screen, rebinds "hit" to F, resets it, and leaves.
void autoplay(App& app, Demo& demo) {
    InputActions& actions = app.actions();
    switch (demo.frame) {
        case 30:
            rumbleHit(app);
            ++demo.hits;
            demo.flash = 0.2F;
            break;
        case 50:
            demo.menuOpen = true;
            demo.chosen = 0;
            break;
        case 60:
            actions.clear(demo.actions.hit);
            actions.bind(demo.actions.hit, ActionSource{Key::F});
            break;
        case 90:
            actions.resetToDefaults(demo.actions.hit);
            break;
        case 100:
            demo.menuOpen = false;
            break;
        default:
            break;
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    Demo demo;
    for (int i = 1; i < argc; ++i) {
        demo.autoplay = demo.autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: input actions", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    demo.actions = defineActions(app.actions());
    demo.rows = {demo.actions.hit, demo.actions.run, demo.actions.menu};
    const SaveData file(app.mounts(), std::string(kBindingsFile));
    if (!demo.autoplay) {
        teserra::engine::loadInputBindings(app.actions(), file);
    }

    Scene& level = app.scenes().create("input actions");
    demo.camera = level.spawn();
    level.add<Transform>(demo.camera);
    level.add<Camera>(demo.camera, Camera{.projection = Orthographic{.height = 10.0F},
                                          .clearColor = {.r = 0.07F, .g = 0.08F, .b = 0.11F, .a = 1.0F}});
    level.add<CameraShake>(demo.camera);
    demo.hero = level.spawn();
    level.add<Transform>(demo.hero);
    level.add<Text>(demo.hero,
                    Text{.text = "@", .size = 1.2F, .align = TextAlign::Center, .pivot = {0.5F, 0.5F}});
    demo.hud = level.spawn();
    level.add<Transform>(demo.hud, Transform{.position = {-8.5F, 4.6F, 0.0F}});
    level.add<Text>(demo.hud,
                    Text{.text = {}, .size = 0.4F, .color = {.r = 0.8F, .g = 0.85F, .b = 1.0F, .a = 1.0F}});
    demo.rebind = level.spawn();
    level.add<Transform>(demo.rebind, Transform{.position = {-6.0F, 2.0F, 1.0F}});
    level.add<Text>(
        demo.rebind,
        Text{.text = {}, .size = 0.45F, .color = {.r = 1.0F, .g = 0.85F, .b = 0.3F, .a = 1.0F}, .layer = 5});

    const int exitCode =
        app.run(level, {.update = [&](App& running, f32 seconds) {
                    ++demo.frame;
                    const Input& input = running.input();
                    InputActions& actions = running.actions();
                    if (input.wasPressed(Key::Escape)) {
                        running.quit();
                    }
                    if (demo.autoplay) {
                        autoplay(running, demo);
                    } else if (actions.wasPressed(demo.actions.menu) && !demo.waiting) {
                        demo.menuOpen = !demo.menuOpen;
                    }
                    Text& hud = level.world().get<Text>(demo.hud);
                    Text& screen = level.world().get<Text>(demo.rebind);
                    if (demo.menuOpen) {
                        if (!demo.autoplay) {
                            updateMenu(running, demo);
                        }
                        screen.text = rebindScreen(demo, actions);
                    } else {
                        screen.text.clear();
                        Transform& hero = level.world().get<Transform>(demo.hero);
                        const f32 speed = actions.isDown(demo.actions.run) ? 9.0F : 4.5F;
                        const Vec2 move = actions.vector(demo.actions.move);
                        hero.position.x += move.x * speed * seconds;
                        hero.position.y += move.y * speed * seconds;
                        if (actions.wasPressed(demo.actions.hit)) {
                            ++demo.hits;
                            demo.flash = 0.2F;
                            level.world().get<CameraShake>(demo.camera).add(0.6F);
                            rumbleHit(running);
                        }
                    }
                    demo.flash = std::max(demo.flash - seconds, 0.0F);
                    level.world().get<Text>(demo.hero).color =
                        demo.flash > 0.0F ? Color{.r = 1.0F, .g = 0.2F, .b = 0.2F, .a = 1.0F}
                                          : Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
                    hud.text = std::format(
                        "Hits: {}   Device: {}   Gamepad rumble: {}\n{}", demo.hits,
                        actions.lastDevice() == InputDevice::Gamepad ? "gamepad" : "keyboard and mouse",
                        running.input().firstGamepad() &&
                                running.platform().canRumble(*running.input().firstGamepad())
                            ? "yes"
                            : "no",
                        demo.menuOpen ? ""
                                      : std::format("WASD or stick moves, {} hits, {} rebinds",
                                                    actions.prompt(demo.actions.hit, running.input()),
                                                    actions.prompt(demo.actions.menu, running.input())));
                }});
    // The bindings of the player stay for the next run.
    if (!demo.autoplay) {
        if (const auto saved = teserra::engine::saveInputBindings(app.actions(), file); !saved) {
            TESERRA_LOG_WARN(LogCategory::App, "Cannot save the bindings: {}", saved.error());
        }
    }
    log::flush();
    return exitCode;
}
