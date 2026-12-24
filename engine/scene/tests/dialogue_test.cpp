// Variables and dialogue (#682): quest flags that compare, interpolate and save, and a conversation file that
// a runner walks.

#include <teserra/scene/dialogue.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/save_data.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/variables.hpp>
#include <teserra/scene/variables_file.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr std::string_view kElder = R"({"version": 1, "start": "greet", "nodes": {
  "greet": {"type": "line", "speaker": "Elder", "text": "Welcome, {name}. You have {gold} gold.", "next": "ask"},
  "ask": {"type": "choice", "options": [
      {"text": "I need work", "next": "work"},
      {"text": "Pay the toll of {toll}", "next": "paid", "if": {"var": "gold", "op": ">=", "value": 10}},
      {"text": "Goodbye", "next": "bye", "if": {"not": {"var": "metElder", "op": "==", "value": true}}}]},
  "paid": {"type": "set", "var": "gold", "add": -10, "next": "work"},
  "work": {"type": "set", "var": "metElder", "value": true, "next": "check"},
  "check": {"type": "branch", "if": {"all": [{"var": "metElder", "op": "==", "value": true},
                                              {"any": [{"var": "gold", "op": "<", "value": 5},
                                                       {"var": "name", "op": "==", "value": "Ada"}]}]},
            "then": "thanks", "else": "bye"},
  "thanks": {"type": "line", "speaker": "Elder", "text": "Thank you."},
  "bye": {"type": "end"}}})";

std::shared_ptr<const DialogueDef> elder() {
    Result<DialogueDef> def = DialogueDef::parse(kElder);
    REQUIRE(def.has_value());
    return std::make_shared<DialogueDef>(std::move(*def));
}

} // namespace

TEST_CASE("Variables: typed values, numbers across types, and a bounded API", "[scene][variables]") {
    Variables vars;
    vars.set("gold", 12);
    vars.set("speed", 1.5F);
    vars.set("name", "Ada"); // a string literal, not a boolean
    vars.set("met", true);
    CHECK(vars.get<i32>("gold").value_or(0) == 12);
    CHECK(vars.getOr<std::string>("name", "") == "Ada");
    CHECK(vars.getOr<bool>("met", false));
    CHECK_FALSE(vars.get<f32>("gold").has_value()); // another type
    CHECK(vars.number("gold").value_or(0.0) == 12.0);
    CHECK(vars.number("speed").value_or(0.0) == 1.5);
    CHECK_FALSE(vars.number("name").has_value());
    CHECK(vars.size() == 4);
    vars.set("gold", 3); // replaced
    CHECK(vars.get<i32>("gold").value_or(0) == 3);
    vars.erase("gold");
    CHECK_FALSE(vars.has("gold"));
    std::vector<std::string> names;
    vars.forEach([&](const std::string& name, const Variables::Value&) { names.push_back(name); });
    CHECK(names == std::vector<std::string>{"met", "name", "speed"}); // sorted
}

TEST_CASE("test: comparisons by type, and a missing variable fails but for !=", "[scene][variables]") {
    Variables vars;
    vars.set("gold", 12);
    vars.set("ratio", 0.5F);
    vars.set("met", true);
    vars.set("name", "Ada");
    CHECK(compareVariable(vars, "gold", CompareOp::AtLeast, Variables::Value{10}));
    CHECK(compareVariable(vars, "gold", CompareOp::Less,
                          Variables::Value{12.5F})); // an integer against a float
    CHECK(compareVariable(vars, "ratio", CompareOp::Equal, Variables::Value{0.5F}));
    CHECK(compareVariable(vars, "met", CompareOp::Equal, Variables::Value{true}));
    CHECK_FALSE(
        compareVariable(vars, "met", CompareOp::Greater, Variables::Value{false})); // no order for booleans
    CHECK(compareVariable(vars, "name", CompareOp::Less, Variables::Value{std::string("Bob")}));
    CHECK_FALSE(
        compareVariable(vars, "name", CompareOp::Equal, Variables::Value{3})); // a string against a number
    CHECK(compareVariable(vars, "name", CompareOp::NotEqual, Variables::Value{3}));
    CHECK_FALSE(compareVariable(vars, "nothing", CompareOp::Equal, Variables::Value{0}));
    CHECK(compareVariable(vars, "nothing", CompareOp::NotEqual, Variables::Value{0}));
    for (const CompareOp op : {CompareOp::Equal, CompareOp::NotEqual, CompareOp::Less, CompareOp::AtMost,
                               CompareOp::Greater, CompareOp::AtLeast}) {
        CHECK(compareOpFromName(compareOpName(op)) == op);
    }
    CHECK_FALSE(compareOpFromName("=~").has_value());
}

TEST_CASE("interpolate: {name} takes the variable, braces double, unknown names stay", "[scene][variables]") {
    Variables vars;
    vars.set("name", "Ada");
    vars.set("gold", 12);
    vars.set("rate", 0.5F);
    vars.set("met", true);
    CHECK(interpolate("Hi {name}, {gold} gold, {rate}, {met}.", vars) == "Hi Ada, 12 gold, 0.5, true.");
    CHECK(interpolate("{{literal}} and {nothing} and {unclosed", vars) ==
          "{literal} and {nothing} and {unclosed");
}

namespace {

struct Storage {
    Storage() {
        files.addDirectory("/user/game");
        REQUIRE(mounts.mount("user", "/user/game"));
    }
    test::MemoryFileSystem files{"/game"};
    assets::MountTable mounts{files};
    assets::SaveData file{mounts, "user://variables.json"};
};

} // namespace

TEST_CASE("Variables: setting a number or a boolean that is set already allocates nothing",
          "[scene][variables][allocation]") {
    Variables vars;
    // Names longer than a string keeps inside itself: a copy of the name would allocate.
    vars.set("speed_of_the_hero_this_frame", 0.0F);
    vars.set("attack_was_pressed_this_frame", false);
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        for (int frame = 0; frame < 10; ++frame) {
            vars.set("speed_of_the_hero_this_frame", static_cast<f32>(frame));
            vars.set("attack_was_pressed_this_frame", frame % 2 == 0);
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(vars.getOr<f32>("speed_of_the_hero_this_frame", 0.0F) == 9.0F);
    CHECK_FALSE(vars.getOr<bool>("attack_was_pressed_this_frame", true));
    vars.set("speed_of_the_hero_this_frame", 3); // another type replaces it
    CHECK(vars.getOr<i32>("speed_of_the_hero_this_frame", 0) == 3);
    CHECK(vars.size() == 2);
}

TEST_CASE("Variables: saved through user:// and loaded back, with the types they had", "[scene][variables]") {
    Storage storage;
    Variables vars;
    vars.set("gold", 12);
    vars.set("rate", 0.25F);
    vars.set("met", true);
    vars.set("name", "Ada \"the\" Lovelace");
    REQUIRE(saveVariables(vars, storage.file).has_value());

    Variables loaded;
    loaded.set("gold", 99); // replaced by the file
    loaded.set("other", 1); // stays
    const VariablesLoad result = loadVariables(loaded, storage.file);
    CHECK(result.loaded);
    CHECK(result.skipped == 0);
    CHECK(loaded.get<i32>("gold").value_or(0) == 12);
    CHECK(loaded.get<f32>("rate").value_or(0.0F) == 0.25F);
    CHECK(loaded.getOr<bool>("met", false));
    CHECK(loaded.getOr<std::string>("name", "") == "Ada \"the\" Lovelace");
    CHECK(loaded.get<i32>("other").value_or(0) == 1);
}

TEST_CASE("Variables: a first run, a corrupt file and another version leave them as they were",
          "[scene][variables]") {
    const test::LogCapture logs;
    Storage storage;
    Variables vars;
    vars.set("gold", 5);
    CHECK_FALSE(loadVariables(vars, storage.file).loaded); // first run
    storage.files.addTextFile("/user/game/variables.json", "{not json");
    CHECK_FALSE(loadVariables(vars, storage.file).loaded);
    storage.files.addTextFile("/user/game/variables.json", R"({"version": 9, "variables": {"gold": 1}})");
    CHECK_FALSE(loadVariables(vars, storage.file).loaded);
    CHECK(vars.get<i32>("gold").value_or(0) == 5);
    storage.files.addTextFile("/user/game/variables.json",
                              R"({"version": 1, "variables": {"gold": 7, "list": [1], "nested": {}}})");
    const VariablesLoad partial = loadVariables(vars, storage.file);
    CHECK(partial.loaded);
    CHECK(partial.skipped == 2); // an array and an object are no variables
    CHECK(vars.get<i32>("gold").value_or(0) == 7);
}

TEST_CASE("DialogueDef: a conversation file is parsed with its targets checked", "[scene][dialogue]") {
    const std::shared_ptr<const DialogueDef> def = elder();
    CHECK(def->nodes().size() == 7);
    CHECK(def->nodes()[def->start()].id == "greet");
    CHECK(def->find("work") != kDialogueEnd);
    CHECK(def->find("nowhere") == kDialogueEnd);
}

TEST_CASE("DialogueDef: files that cannot be a conversation are refused with the node named",
          "[scene][dialogue]") {
    const auto refused = [](std::string_view text) { return !DialogueDef::parse(text).has_value(); };
    CHECK(refused("{not json"));
    CHECK(refused(R"({"version": 2, "start": "a", "nodes": {"a": {"type": "end"}}})"));
    CHECK(refused(R"({"version": 1, "nodes": {"a": {"type": "end"}}})"));               // no start
    CHECK(refused(R"({"version": 1, "start": "b", "nodes": {"a": {"type": "end"}}})")); // start is no node
    CHECK(refused(
        R"({"version": 1, "start": "a", "nodes": {"a": {"type": "line", "text": "x", "next": "b"}}})"));
    CHECK(refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "dance"}}})"));
    CHECK(refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "line"}}})")); // no text
    CHECK(refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "choice", "options": []}}})"));
    CHECK(
        refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "set", "var": "x", "add": true}}})"));
    CHECK(refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "branch",
        "if": {"var": "x", "op": "=~", "value": 1}}}})"));
    CHECK_FALSE(refused(R"({"version": 1, "start": "a", "nodes": {"a": {"type": "line", "text": "x"}}})"));
}

TEST_CASE("DialogueRunner: lines, choices that depend on variables, sets and branches", "[scene][dialogue]") {
    Variables vars;
    vars.set("name", "Ada");
    vars.set("gold", 12);
    vars.set("toll", 10);
    DialogueRunner runner{elder()};
    const DialogueState first = runner.start(vars);
    REQUIRE(first.kind == DialogueState::Kind::Line);
    CHECK(first.speaker == "Elder");
    CHECK(first.text == "Welcome, Ada. You have 12 gold.");

    const DialogueState asked = runner.advance();
    REQUIRE(asked.kind == DialogueState::Kind::Choices);
    REQUIRE(asked.choices.size() == 3); // work, pay (gold >= 10), goodbye (not yet met)
    CHECK(asked.choices[1].text == "Pay the toll of 10");
    CHECK(runner.advance().kind == DialogueState::Kind::Choices); // nothing to advance at a choice

    CHECK_FALSE(runner.choose(3)); // not a position
    REQUIRE(runner.choose(1));     // pay: gold 12 - 10 = 2, then work, then the branch on gold < 5
    CHECK(vars.get<i32>("gold").value_or(0) == 2);
    CHECK(vars.getOr<bool>("metElder", false));
    REQUIRE(runner.state().kind == DialogueState::Kind::Line);
    CHECK(runner.state().text == "Thank you.");
    CHECK(runner.advance().kind == DialogueState::Kind::Ended); // a line with no next ends it
    CHECK(runner.ended());
}

TEST_CASE("DialogueRunner: options whose condition fails are hidden, and the other branch is taken",
          "[scene][dialogue]") {
    Variables vars;
    vars.set("name", "Bob");
    vars.set("gold", 3); // cannot pay
    DialogueRunner runner{elder()};
    static_cast<void>(runner.start(vars));
    const DialogueState asked = runner.advance();
    REQUIRE(asked.choices.size() == 2);
    CHECK(asked.choices[0].text == "I need work");
    CHECK(asked.choices[1].text == "Goodbye");
    REQUIRE(runner.choose(0)); // work: met, gold 3 < 5 so thanks
    CHECK(runner.state().text == "Thank you.");

    Variables rich;
    rich.set("name", "Bob");
    rich.set("gold", 100);
    DialogueRunner other{elder()};
    static_cast<void>(other.start(rich));
    static_cast<void>(other.advance());
    REQUIRE(other.choose(0)); // work: met, gold not < 5 and the name is not Ada: the branch ends it
    CHECK(other.ended());
}

TEST_CASE("DialogueRunner: a conversation that only sets and branches in a loop ends at the bound",
          "[scene][dialogue]") {
    const test::LogCapture logs;
    const Result<DialogueDef> def = DialogueDef::parse(R"({"version": 1, "start": "a", "nodes": {
        "a": {"type": "set", "var": "n", "add": 1, "next": "b"},
        "b": {"type": "branch", "if": {"var": "n", "op": ">=", "value": 0}, "then": "a", "else": "a"}}})");
    REQUIRE(def.has_value());
    Variables vars;
    DialogueRunner runner{std::make_shared<DialogueDef>(*def)};
    CHECK(runner.start(vars).kind == DialogueState::Kind::Ended);
    CHECK(vars.get<i32>("n").value_or(0) == 500); // 1000 steps, half of them sets
}

TEST_CASE("DialogueRunner: a choice with no option that can be taken ends the conversation",
          "[scene][dialogue]") {
    const test::LogCapture logs;
    const Result<DialogueDef> def = DialogueDef::parse(R"({"version": 1, "start": "a", "nodes": {
        "a": {"type": "choice", "options": [{"text": "x", "if": {"var": "k", "op": "==", "value": 1}}]}}})");
    REQUIRE(def.has_value());
    Variables vars;
    DialogueRunner runner{std::make_shared<DialogueDef>(*def)};
    CHECK(runner.start(vars).kind == DialogueState::Kind::Ended);
}

TEST_CASE("DialogueFile: a dialogue file is an asset that reloads, and a broken edit keeps the old one",
          "[scene][dialogue][assets]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile("/game/elder.tdialogue", R"({"version": 1, "start": "a", "nodes": {
        "a": {"type": "line", "speaker": "Elder", "text": "Hello.", "next": "b"},
        "b": {"type": "end"}}})");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registerSceneAssetLoaders(registry);
    const assets::Asset<DialogueFile> file = registry.load<DialogueFile>("assets://elder.tdialogue");
    REQUIRE(file.isLoaded());
    const u32 first = file.version();

    Variables vars;
    DialogueRunner walking{file.get().definition};
    CHECK(walking.start(vars).text == "Hello.");

    files.addTextFile("/game/elder.tdialogue", R"({"version": 1, "start": "a", "nodes": {
        "a": {"type": "line", "speaker": "Elder", "text": "Welcome back.", "next": "b"},
        "b": {"type": "end"}}})");
    REQUIRE(registry.reload(file.id()).has_value());
    CHECK(file.version() != first);
    DialogueRunner fresh{file.get().definition};
    CHECK(fresh.start(vars).text == "Welcome back.");
    CHECK(walking.state().text == "Hello."); // the runner that was walking keeps its conversation

    // A file that is not a good dialogue is refused, naming the node, and the asset keeps the old one.
    files.addTextFile("/game/elder.tdialogue", R"({"version": 1, "start": "a", "nodes": {
        "a": {"type": "line", "text": "x", "next": "nowhere"}}})");
    CHECK_FALSE(registry.reload(file.id()).has_value());
    DialogueRunner after{file.get().definition};
    CHECK(after.start(vars).text == "Welcome back.");
}
