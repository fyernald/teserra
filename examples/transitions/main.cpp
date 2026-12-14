// Transitions (#752, docs/architecture/ecs.md#scene-fade): two scenes, and App::transitionTo() that fades the
// picture to a color, switches scenes while it is covered and fades back in. The fade counts real time, so it
// goes on while the game is paused.
//
//   Space or Enter   go to the other scene with a fade to black
//   W                the same with a fade to white
//   Esc              quit
//
//   teserra_transitions                                  until Escape or close
//   teserra_transitions --autoplay --frames 150          smoke run: changes scenes by itself

#include <teserra/teserra.hpp>

#include <string_view>

using namespace teserra::prelude;

namespace {

// A scene of one color with its name in the middle.
Scene& makeScene(App& app, std::string_view name, Color background, Color text) {
    Scene& level = app.scenes().create(std::string(name));
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}, .clearColor = background});
    const Entity label = level.spawn();
    level.add<Transform>(label);
    level.add<Text>(label, Text{.text = std::string(name),
                                .size = 2.0F,
                                .color = text,
                                .align = TextAlign::Center,
                                .pivot = {0.5F, 0.5F}});
    const Entity hint = level.spawn();
    level.add<Transform>(hint, Transform{.position = {0.0F, -4.0F, 0.0F}});
    level.add<Text>(hint, Text{.text = "Space: fade to black   W: fade to white",
                               .size = 0.4F,
                               .color = text,
                               .align = TextAlign::Center,
                               .pivot = {0.5F, 0.5F}});
    return level;
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: transitions", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    Scene& day = makeScene(app, "Day", {.r = 0.45F, .g = 0.65F, .b = 0.95F, .a = 1.0F},
                           {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    Scene& night = makeScene(app, "Night", {.r = 0.04F, .g = 0.05F, .b = 0.14F, .a = 1.0F},
                             {.r = 1.0F, .g = 0.85F, .b = 0.4F, .a = 1.0F});

    u32 frame = 0;
    const int exitCode =
        app.run(day, {.update = [&](App& running, f32) {
                    ++frame;
                    const Input& input = running.input();
                    if (input.wasPressed(Key::Escape)) {
                        running.quit();
                    }
                    const bool toBlack = input.wasPressed(Key::Space) || input.wasPressed(Key::Enter) ||
                                         (autoplay && frame % 50 == 20);
                    const bool toWhite = input.wasPressed(Key::W) || (autoplay && frame % 50 == 45);
                    if (toBlack || toWhite) {
                        Scene& other = running.scenes().active() == &day ? night : day;
                        const Color color = toWhite ? Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}
                                                    : Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
                        // Refused while a fade runs: the keys do nothing until it is done.
                        static_cast<void>(running.transitionTo(other, {.seconds = 0.8F, .color = color}));
                    }
                }});
    log::flush();
    return exitCode;
}
