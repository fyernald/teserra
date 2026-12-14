// The Dialogue window (#682): the variables of a game as rows, the running conversation as lines (a line, the
// choices with where each leads, a conversation that is over), and the window drawing.

#include <teserra/debug_ui/dialogue_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;
using namespace teserra::scene;

namespace {

constexpr std::string_view kTalk = R"({"version": 1, "start": "greet", "nodes": {
  "greet": {"type": "line", "speaker": "Elder", "text": "Welcome, {name}.", "next": "ask"},
  "ask": {"type": "choice", "options": [
      {"text": "I need work", "next": "work"},
      {"text": "Goodbye", "next": "bye"}]},
  "work": {"type": "set", "var": "metElder", "value": true, "next": "bye"},
  "bye": {"type": "end"}}})";

std::shared_ptr<const DialogueDef> talk() {
    Result<DialogueDef> def = DialogueDef::parse(kTalk);
    REQUIRE(def.has_value());
    return std::make_shared<DialogueDef>(std::move(*def));
}

} // namespace

TEST_CASE("listVariables: one row per variable with its kind and value, sorted", "[debug_ui][dialogue]") {
    Variables variables;
    variables.set("name", "Ada");
    variables.set("gold", 12);
    variables.set("speed", 1.5F);
    variables.set("metElder", true);
    std::vector<VariableRow> rows;
    listVariables(variables, rows);
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].name == "gold");
    CHECK(rows[0].kind == "int");
    CHECK(rows[0].value == "12");
    CHECK(rows[1].name == "metElder");
    CHECK(rows[1].kind == "flag");
    CHECK(rows[1].value == "true");
    CHECK(rows[2].name == "name");
    CHECK(rows[2].kind == "text");
    CHECK(rows[2].value == "\"Ada\"");
    CHECK(rows[3].kind == "float");
    CHECK(rows[3].value == "1.5");
    listVariables(Variables{}, rows);
    CHECK(rows.empty());
}

TEST_CASE("describeConversation: a line, the choices with their targets, and the end",
          "[debug_ui][dialogue]") {
    CHECK(describeConversation(nullptr) == std::vector<std::string>{"No conversation."});

    Variables variables;
    variables.set("name", "Ada");
    DialogueRunner runner{talk()};
    CHECK(describeConversation(&runner) == std::vector<std::string>{"Not running (ended or not started)."});

    runner.start(variables);
    CHECK(describeConversation(&runner) ==
          std::vector<std::string>{"Line at 'greet'", "Elder: Welcome, Ada."});
    runner.advance();
    CHECK(describeConversation(&runner) ==
          std::vector<std::string>{"Choice at 'ask'", "1. I need work -> work", "2. Goodbye -> bye"});
    CHECK(runner.choose(0));
    CHECK(describeConversation(&runner) == std::vector<std::string>{"Not running (ended or not started)."});
}

TEST_CASE("DialogueWindow: draws a conversation with variables, and nothing at all", "[debug_ui][dialogue]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    Variables variables;
    const Variables none;
    variables.set("gold", 3);
    DialogueRunner runner{talk()};
    runner.start(variables);
    DialogueWindow window;
    bool full = true;
    debugUi->addWindow("Dialogue", [&] { window.draw(full ? &runner : nullptr, full ? variables : none); });
    for (int frameIndex = 0; frameIndex < 3; ++frameIndex) {
        full = frameIndex < 2;
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }
    CHECK(debugUi->drawData()->TotalVtxCount > 0);
}
