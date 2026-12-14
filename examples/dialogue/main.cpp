// Dialogue (#682, docs/architecture/ecs.md#dialogue): a conversation from a JSON file walked by a
// DialogueRunner, its lines typed out by a TypedText, choices picked with the number keys, and the flags it
// sets saved through user:// so the elder remembers the traveler after a restart. The debug UI (the ` key)
// has a Dialogue window with the running node and the variables.
//
//   Space or Enter   shows the rest of a line while it types, then moves on
//   1, 2, 3          picks a choice
//   R                starts the conversation again (the flags stay)
//   Esc              quit
//
//   teserra_dialogue                                 until Escape or close
//   teserra_dialogue --autoplay --frames 150         smoke run: plays itself, saves nothing
//   (delete user://dialogue.json, in the game's save folder, to be a stranger again)

#include <teserra/scene/dialogue.hpp>
#include <teserra/scene/variables_file.hpp>
#include <teserra/teserra.hpp>
#if TESERRA_WITH_DEBUG_UI
#include <teserra/debug_ui/dialogue_window.hpp>
#endif

#include <format>
#include <memory>
#include <string>
#include <string_view>

using namespace teserra::prelude;
using teserra::Result;
using teserra::scene::DialogueDef;
using teserra::scene::DialogueRunner;
using teserra::scene::DialogueState;
using teserra::scene::loadVariables;
using teserra::scene::saveVariables;
using teserra::scene::TypedText;
using teserra::scene::Variables;

namespace {

// The conversation: lines with a speaker, a choice (one option only when the traveler has the gold), a flag
// that is set, and a branch on a flag that an earlier visit left.
constexpr std::string_view kElder = R"({
  "version": 1,
  "start": "greet",
  "nodes": {
    "greet": {"type": "branch", "if": {"var": "metElder", "op": "==", "value": true},
              "then": "welcome_back", "else": "first"},
    "first": {"type": "line", "speaker": "Elder",
              "text": "A stranger! Welcome, {name}. The road from the coast is long.", "next": "ask"},
    "welcome_back": {"type": "line", "speaker": "Elder",
                     "text": "{name}, you are back. {visits} visits now, and the fire is still warm.",
                     "next": "ask"},
    "ask": {"type": "choice", "options": [
        {"text": "I need work.", "next": "work"},
        {"text": "Pay the toll of {toll} gold.", "next": "paid", "if": {"var": "gold", "op": ">=", "value": 10}},
        {"text": "Just passing through.", "next": "bye"}]},
    "paid": {"type": "set", "var": "gold", "add": -10, "next": "toll_paid"},
    "toll_paid": {"type": "line", "speaker": "Elder", "text": "Fair. The gate is open for you.", "next": "bye"},
    "work": {"type": "set", "var": "hasWork", "value": true, "next": "work_line"},
    "work_line": {"type": "line", "speaker": "Elder",
                  "text": "The mill needs hands. Ask for Ada there, and tell her I sent you.", "next": "bye"},
    "bye": {"type": "set", "var": "metElder", "value": true, "next": "end_line"},
    "end_line": {"type": "line", "speaker": "Elder", "text": "Safe travels."}
  }
})";

constexpr std::string_view kSaveFile = "user://dialogue.json";

// What the example draws and where the conversation is.
struct Talk {
    Variables variables;
    std::unique_ptr<DialogueRunner> runner;
    Entity speaker{};
    Entity body{};
    Entity choices{};
    Entity status{};
    bool autoplay = false;
    bool saved = false; // the flags of this conversation are in the file
    u32 frame = 0;
};

Entity addText(Scene& level, Vec3 position, Text text) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = position});
    level.add<Text>(entity, std::move(text));
    return entity;
}

// Puts the runner's state on the screen: the speaker, the line (typed out) and the choices (when it is
// typed).
void show(Scene& level, Talk& talk) {
    const DialogueState& state = talk.runner->state();
    level.world().get<Text>(talk.speaker).text = state.speaker;
    TypedText& typed = level.world().get<TypedText>(talk.body);
    switch (state.kind) {
        case DialogueState::Kind::Line:
            typed.show(state.text);
            break;
        case DialogueState::Kind::Choices:
            typed.show("What do you say?");
            break;
        case DialogueState::Kind::Ended:
            typed.show("(The conversation is over. R talks again.)");
            break;
    }
    level.world().get<Text>(talk.choices).text.clear();
}

// The choices appear when the question has been typed.
void showChoices(Scene& level, Talk& talk) {
    const DialogueState& state = talk.runner->state();
    Text& choices = level.world().get<Text>(talk.choices);
    if (state.kind != DialogueState::Kind::Choices || !level.world().get<TypedText>(talk.body).finished()) {
        return;
    }
    if (!choices.text.empty()) {
        return;
    }
    usize number = 1;
    for (const DialogueState::Choice& choice : state.choices) {
        choices.text += std::format("{}. {}\n", number++, choice.text);
    }
}

void startTalk(Scene& level, Talk& talk) {
    talk.variables.set("visits", talk.variables.getOr<i32>("visits", 0) + 1);
    talk.variables.set("toll", 10);
    talk.saved = false;
    talk.runner->start(talk.variables);
    show(level, talk);
}

// What the player did this frame: confirm, or the number of a choice (0 is none).
struct Pressed {
    bool confirm = false;
    usize choice = 0;
    bool restart = false;
};

Pressed read(const Input& input, Talk& talk) {
    Pressed pressed{.confirm = input.wasPressed(Key::Space) || input.wasPressed(Key::Enter),
                    .restart = input.wasPressed(Key::R)};
    if (input.wasPressed(Key::Digit1)) {
        pressed.choice = 1;
    } else if (input.wasPressed(Key::Digit2)) {
        pressed.choice = 2;
    } else if (input.wasPressed(Key::Digit3)) {
        pressed.choice = 3;
    }
    if (talk.autoplay && talk.frame % 20 == 0) {
        pressed.confirm = true;
        pressed.choice = talk.runner->state().kind == DialogueState::Kind::Choices ? 1 : 0;
        pressed.restart = talk.runner->ended() && talk.frame % 60 == 0;
    }
    return pressed;
}

void save(App& app, Talk& talk) {
    talk.saved = true;
    if (talk.autoplay) {
        return;
    }
    if (const Result<void> saved =
            saveVariables(talk.variables, SaveData(app.mounts(), std::string(kSaveFile)));
        !saved) {
        TESERRA_LOG_WARN(LogCategory::App, "The conversation could not be saved: {}", saved.error());
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    App app{{.title = "Teserra: dialogue", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    Talk talk;
    for (int i = 1; i < argc; ++i) {
        talk.autoplay = talk.autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    talk.variables.set("name", "Traveler");
    talk.variables.set("gold", 12);
    if (!talk.autoplay) {
        loadVariables(talk.variables, SaveData(app.mounts(), std::string(kSaveFile)));
    }
    Result<DialogueDef> def = DialogueDef::parse(kElder);
    if (!def) {
        TESERRA_LOG_ERROR(LogCategory::App, "The conversation is not valid: {}", def.error());
        return 1;
    }
    talk.runner = std::make_unique<DialogueRunner>(std::make_shared<DialogueDef>(std::move(*def)));

    Scene& level = app.scenes().create("dialogue");
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F},
                                     .clearColor = {.r = 0.06F, .g = 0.07F, .b = 0.1F, .a = 1.0F}});
    talk.speaker =
        addText(level, {-8.0F, 3.0F, 0.0F},
                Text{.text = {}, .size = 0.7F, .color = {.r = 1.0F, .g = 0.75F, .b = 0.2F, .a = 1.0F}});
    talk.body = addText(level, {-8.0F, 2.0F, 0.0F}, Text{.text = {}, .size = 0.6F, .wrapWidth = 16.0F});
    level.add<TypedText>(talk.body, TypedText{.charsPerSecond = 45.0F});
    talk.choices =
        addText(level, {-8.0F, -1.0F, 0.0F},
                Text{.text = {}, .size = 0.55F, .color = {.r = 0.7F, .g = 0.85F, .b = 1.0F, .a = 1.0F}});
    talk.status = addText(level, {-8.0F, -4.2F, 0.0F},
                          Text{.text = "Space: continue   1 2 3: choose   R: again   Esc: quit",
                               .size = 0.3F,
                               .color = {.r = 0.6F, .g = 0.6F, .b = 0.65F, .a = 1.0F}});
    startTalk(level, talk);

#if TESERRA_WITH_DEBUG_UI
    // A Dialogue window next to the engine's: the running node and every variable.
    teserra::debugui::DialogueWindow window;
    app.debugUi().addWindow("Dialogue", [&] { window.draw(talk.runner.get(), talk.variables); });
#endif

    const int exitCode = app.run(
        level, {.update = [&](App& running, f32) {
            const Input& input = running.input();
            ++talk.frame;
            if (input.wasPressed(Key::Escape)) {
                running.quit();
            }
            const Pressed pressed = read(input, talk);
            TypedText& typed = level.world().get<TypedText>(talk.body);
            const DialogueState::Kind kind = talk.runner->state().kind;
            if (pressed.restart && kind == DialogueState::Kind::Ended) {
                startTalk(level, talk);
            } else if (pressed.confirm && typed.confirm() && kind == DialogueState::Kind::Line) {
                talk.runner->advance();
                show(level, talk);
            } else if (pressed.choice > 0 && typed.finished() && kind == DialogueState::Kind::Choices &&
                       talk.runner->choose(pressed.choice - 1)) {
                show(level, talk);
            }
            if (talk.runner->ended() && !talk.saved) {
                save(running, talk);
            }
            showChoices(level, talk);
        }});
    log::flush();
    return exitCode;
}
