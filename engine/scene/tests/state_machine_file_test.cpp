// State machines from JSON (#680, part of #606): the states and transitions are data a designer edits, the
// actions and conditions are functions the game names in a registry.

#include <teserra/scene/state_machine_file.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

std::vector<std::string> gLog;
bool gNear = false;

void look(StateContext&) {
    gLog.emplace_back("look");
}
void startRun(StateContext&) {
    gLog.emplace_back("start run");
}
void follow(StateContext&) {
    gLog.emplace_back("follow");
}
void stopRun(StateContext&) {
    gLog.emplace_back("stop run");
}
bool playerNear(const StateContext&) {
    return gNear;
}
bool playerGone(const StateContext&) {
    return !gNear;
}

StateMachineRegistry registry() {
    StateMachineRegistry result;
    result.addAction("look", look);
    result.addAction("startRun", startRun);
    result.addAction("follow", follow);
    result.addAction("stopRun", stopRun);
    result.addCondition("playerNear", playerNear);
    result.addCondition("playerGone", playerGone);
    return result;
}

constexpr std::string_view kGuard = R"({"version": 1,
  "states": [{"name": "Idle", "onUpdate": "look"},
             {"name": "Chase", "onEnter": "startRun", "onUpdate": "follow", "onExit": "stopRun"}],
  "transitions": [{"from": "Idle", "to": "Chase", "when": "playerNear"},
                  {"from": "*", "to": "Idle", "when": "playerGone"}]})";

// The error of reading `json`, or empty if it reads.
std::string failure(std::string_view json) {
    const Result<StateMachineDef> def = parseStateMachine(json, registry());
    return def ? std::string{} : def.error().message;
}

} // namespace

TEST_CASE("State machine files: the states and transitions of the file, with the registry's functions",
          "[scene][state_machine][file]") {
    const Result<StateMachineDef> def = parseStateMachine(kGuard, registry());
    REQUIRE(def.has_value());
    REQUIRE(def->stateCount() == 2);
    CHECK(def->name(0) == "Idle");
    CHECK(def->states()[0].actions.onUpdate == &look);
    CHECK(def->states()[0].actions.onEnter == nullptr);
    CHECK(def->states()[1].actions.onEnter == &startRun);
    CHECK(def->states()[1].actions.onExit == &stopRun);
    REQUIRE(def->transitions().size() == 2);
    CHECK(def->transitions()[0].from == 0);
    CHECK(def->transitions()[0].to == 1);
    CHECK(def->transitions()[0].when == &playerNear);
    CHECK(def->transitions()[1].from == kAnyState);
    CHECK(def->transitions()[1].when == &playerGone);
}

TEST_CASE("State machine files: a machine read from a file runs like one built in code",
          "[scene][state_machine][file]") {
    Result<StateMachineDef> def = parseStateMachine(kGuard, registry());
    REQUIRE(def.has_value());
    gLog.clear();
    gNear = false;
    Scene scene{"guards"};
    scene.systems()
        .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
        .writes<StateMachine>()
        .readsResource<Time>()
        .sendsEvents<StateChanged>();
    const ecs::Entity guard = scene.spawn();
    scene.add<StateMachine>(guard, StateMachine{std::make_shared<StateMachineDef>(std::move(*def))});
    const auto step = [&] {
        scene.time().advance(0.1F, 0.02F);
        scene.run(ecs::Phase::Update);
    };

    step();
    gNear = true;
    step();
    gNear = false;
    step();

    CHECK(gLog == std::vector<std::string>{"look", "start run", "follow", "stop run", "look"});
    CHECK(scene.world().get<StateMachine>(guard).stateName() == "Idle");
}

TEST_CASE("State machine files: a file without transitions is a machine that changes on request",
          "[scene][state_machine][file]") {
    const Result<StateMachineDef> def =
        parseStateMachine(R"({"version": 1, "states": [{"name": "Closed"}, {"name": "Open"}]})", registry());
    REQUIRE(def.has_value());
    CHECK(def->stateCount() == 2);
    CHECK(def->transitions().empty());
}

TEST_CASE("State machine files: a bad file is refused with the place that is wrong",
          "[scene][state_machine][file]") {
    CHECK(failure("[1]").starts_with("A state machine file is an object with \"version\" 1"));
    CHECK(failure(R"({"version": 2, "states": [{"name": "A"}]})")
              .starts_with("A state machine file is an object"));
    CHECK(failure(R"({"version": 1})") == "A state machine file has a list of \"states\"");
    CHECK(failure(R"({"version": 1, "states": []})") == "A state machine file has a list of \"states\"");
    CHECK(failure(R"({"version": 1, "states": [{"onUpdate": "look"}]})") == "states[0] has no \"name\"");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}, {"name": "A"}]})") ==
          "states[1]: a second state named 'A'");
    CHECK(failure(R"({"version": 1, "states": [{"name": "*"}]})") ==
          "states[0]: '*' means every state and names none");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A", "onEnter": "dance"}]})") ==
          "states[0].onEnter: there is no action 'dance'");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A", "onExit": true}]})") ==
          "states[0].onExit: an action is named by a string, not boolean");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}], "transitions": {}})") ==
          "A state machine's \"transitions\" are a list");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}],
                      "transitions": [{"from": "A", "to": "B", "when": "playerNear"}]})") ==
          "transitions[0].to: there is no state 'B'");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}],
                      "transitions": [{"from": "A", "to": "*", "when": "playerNear"}]})") ==
          "transitions[0].to: there is no state '*'");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}],
                      "transitions": [{"to": "A", "when": "playerNear"}]})") ==
          "transitions[0].from: a state is named by a string");
    CHECK(failure(R"({"version": 1, "states": [{"name": "A"}],
                      "transitions": [{"from": "*", "to": "A", "when": "ready"}]})") ==
          "transitions[0].when: there is no condition 'ready'");
    CHECK(
        failure(R"({"version": 1, "states": [{"name": "A"}], "transitions": [{"from": "*", "to": "A"}]})") ==
        "transitions[0].when: there is no condition ''");
    CHECK(failure("{").starts_with("A state machine file is JSON"));
}

TEST_CASE("NamedFunctions: a name finds its function, a second add replaces it, an unknown name finds none",
          "[scene][state_machine][file]") {
    NamedFunctions<StateCondition> conditions;
    conditions.add("near", playerNear);
    conditions.add("near", playerGone);
    CHECK(conditions.find("near") == &playerGone);
    CHECK(conditions.find("far") == nullptr);
    CHECK(conditions.size() == 1);
}
