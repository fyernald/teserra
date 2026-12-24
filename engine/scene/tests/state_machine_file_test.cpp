// State machines from JSON (#680, part of #606): the states and transitions are data a designer edits, the
// actions and conditions are functions the game names in a registry.

#include <teserra/scene/state_machine_file.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <optional>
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

TEST_CASE("StateMachine::setDefinition: the machine goes on in the state of the same name, or starts over",
          "[scene][state_machine][file]") {
    Result<StateMachineDef> first = parseStateMachine(kGuard, registry());
    REQUIRE(first.has_value());
    gLog.clear();
    gNear = true;
    Scene scene{"guards"};
    scene.systems()
        .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
        .writes<StateMachine>()
        .readsResource<Time>()
        .sendsEvents<StateChanged>();
    const ecs::Entity guard = scene.spawn();
    scene.add<StateMachine>(guard, StateMachine{std::make_shared<StateMachineDef>(std::move(*first))});
    scene.time().advance(0.1F, 0.02F);
    scene.run(ecs::Phase::Update);
    StateMachine& machine = scene.world().get<StateMachine>(guard);
    REQUIRE(machine.stateName() == "Chase");

    // The same states in another order: still in Chase, now state 0, with no callback.
    Result<StateMachineDef> reordered = parseStateMachine(
        R"({"version": 1, "states": [{"name": "Chase", "onUpdate": "follow"}, {"name": "Idle"}]})",
        registry());
    REQUIRE(reordered.has_value());
    gLog.clear();
    machine.setDefinition(std::make_shared<StateMachineDef>(std::move(*reordered)));
    CHECK(machine.state() == 0);
    CHECK(machine.stateName() == "Chase");
    CHECK_FALSE(machine.hasRequest());
    CHECK(gLog.empty());

    // Without a Chase state: the first state at the next run, without the old onExit.
    Result<StateMachineDef> other =
        parseStateMachine(R"({"version": 1, "states": [{"name": "Sleep", "onEnter": "look"}]})", registry());
    REQUIRE(other.has_value());
    machine.setDefinition(std::make_shared<StateMachineDef>(std::move(*other)));
    CHECK(machine.state() == kAnyState);
    CHECK(machine.hasRequest());
    scene.time().advance(0.1F, 0.02F);
    scene.run(ecs::Phase::Update);
    CHECK(machine.stateName() == "Sleep");
    CHECK(gLog == std::vector<std::string>{"look"});
}

TEST_CASE("StateMachineSource: a file is read with the scene's functions, and again when it changes",
          "[scene][state_machine][file][assets]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile("/game/guard.tfsm", std::string(kGuard));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry assets{{.mounts = &mounts}};
    registerSceneAssetLoaders(assets);
    const assets::Asset<StateMachineFile> file = assets.load<StateMachineFile>("assets://guard.tfsm");
    REQUIRE(file.isLoaded());

    gLog.clear();
    gNear = false;
    const StateMachineRegistry functions = registry();
    Scene scene{"guards"};
    scene.systems()
        .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
        .writes<StateMachine>()
        .readsResource<Time>()
        .sendsEvents<StateChanged>();
    const ecs::Entity guard = scene.spawn();
    scene.add<StateMachine>(guard);
    scene.add<StateMachineSource>(guard, StateMachineSource{.file = file});
    const auto step = [&] {
        scene.time().advance(0.1F, 0.02F);
        scene.run(ecs::Phase::PreUpdate);
        scene.run(ecs::Phase::Update);
    };
    const auto machine = [&]() -> const StateMachine& { return scene.world().get<StateMachine>(guard); };

    // Without the game's functions the file waits.
    step();
    CHECK(machine().definition() == nullptr);

    scene.world().resource<StateMachineFunctions>().registry = &functions;
    step();
    REQUIRE(machine().definition() != nullptr);
    CHECK(machine().stateName() == "Idle");
    gNear = true;
    step();
    CHECK(machine().stateName() == "Chase");
    const std::shared_ptr<const StateMachineDef> first = machine().definition();

    // The file changes: Chase still there, so the guard goes on chasing with the new definition.
    files.addTextFile("/game/guard.tfsm",
                      R"({"version": 1, "states": [{"name": "Idle"}, {"name": "Chase"}]})");
    REQUIRE(assets.reload(file.id()).has_value());
    step();
    CHECK(machine().definition() != first);
    CHECK(machine().stateName() == "Chase");

    // Without a change nothing is read again; a file that does not read is logged and leaves the definition.
    const std::shared_ptr<const StateMachineDef> second = machine().definition();
    step();
    CHECK(machine().definition() == second);
    files.addTextFile("/game/guard.tfsm",
                      R"({"version": 1, "states": [{"name": "Idle", "onEnter": "dance"}]})");
    REQUIRE(assets.reload(file.id()).has_value());
    step();
    CHECK(machine().definition() == second);
    CHECK(std::ranges::count_if(logs.records(), [](const test::CapturedLog& record) {
              return record.level == LogLevel::Warn &&
                     record.message.find("states[0].onEnter: there is no action 'dance'") !=
                         std::string::npos;
          }) == 1);

    // A file that is not a state machine is refused by the loader, and the asset keeps its text.
    files.addTextFile("/game/guard.tfsm", R"({"version": 1})");
    CHECK_FALSE(assets.reload(file.id()).has_value());
}

TEST_CASE("StateMachine::resumeIn: the named state is entered at the next run, once there is a definition",
          "[scene][state_machine][file]") {
    const test::LogCapture logs; // the unknown name is a warning
    gLog.clear();
    gNear = false;
    Scene scene{"guards"};
    scene.systems()
        .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
        .writes<StateMachine>()
        .readsResource<Time>()
        .sendsEvents<StateChanged>();
    const ecs::Entity guard = scene.spawn();
    scene.add<StateMachine>(guard);
    StateMachine& machine = scene.world().get<StateMachine>(guard);
    const auto step = [&] {
        scene.time().advance(0.1F, 0.02F);
        scene.run(ecs::Phase::Update);
    };

    // No definition yet: the name waits, and the machine does nothing.
    machine.resumeIn("Chase");
    CHECK(machine.pendingState() == "Chase");
    step();
    CHECK(machine.state() == kAnyState);

    // The definition comes: Chase is entered through its onEnter, not Idle.
    Result<StateMachineDef> def = parseStateMachine(kGuard, registry());
    REQUIRE(def.has_value());
    gNear = true; // Chase stays: only playerGone leaves it
    machine.setDefinition(std::make_shared<StateMachineDef>(std::move(*def)));
    CHECK(machine.pendingState().empty());
    step();
    CHECK(machine.stateName() == "Chase");
    CHECK(gLog == std::vector<std::string>{"start run", "follow"});

    // With a definition, the name is used at once; a name it lacks changes nothing.
    gNear = false;
    machine.resumeIn("Idle");
    step();
    CHECK(machine.stateName() == "Idle");
    machine.resumeIn("Sleep");
    CHECK(machine.pendingState().empty());
    CHECK_FALSE(machine.hasRequest());
    CHECK(std::ranges::count_if(logs.records(), [](const test::CapturedLog& record) {
              return record.level == LogLevel::Warn && record.message.find("'Sleep'") != std::string::npos;
          }) == 1);
}

TEST_CASE("StateMachineSource: saved in a scene file with its file's path, and a StateMachine with it",
          "[scene][state_machine][file][scene_file]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/guard.tfsm", std::string(kGuard));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry assets{{.mounts = &mounts}};
    registerSceneAssetLoaders(assets);
    ecs::World world;
    const ecs::Entity guard = world.create();
    world.add<StateMachine>(guard);
    world.add<StateMachineSource>(
        guard,
        StateMachineSource{.file = assets.load<StateMachineFile>("assets://guard.tfsm"), .read = true});

    const Result<std::string> saved =
        writeScene(world, SceneSchema::builtIn(), {.newId = [] { return u64{7}; }, .assets = &assets});
    REQUIRE(saved.has_value());
    CHECK(saved->find(R"("StateMachine": {})") != std::string::npos); // not run yet: no state to save
    CHECK(saved->find(R"("file": "assets://guard.tfsm")") != std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, SceneSchema::builtIn(), *saved, {.assets = &assets});
    REQUIRE(load.has_value());
    REQUIRE(load->entities.size() == 1);
    CHECK(loaded.has<StateMachine>(load->entities[0]));
    const StateMachineSource& source = loaded.get<StateMachineSource>(load->entities[0]);
    CHECK(source.file.id() == assets.load<StateMachineFile>("assets://guard.tfsm").id());
    CHECK_FALSE(source.read); // the system reads it again
}

TEST_CASE("StateMachine: a scene file saves the state it is in, and a loaded machine enters it again",
          "[scene][state_machine][file][scene_file]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/guard.tfsm", std::string(kGuard));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry assets{{.mounts = &mounts}};
    registerSceneAssetLoaders(assets);
    const StateMachineRegistry functions = registry();
    const auto makeScene = [&](std::string_view name) {
        auto scene = std::make_unique<Scene>(std::string(name));
        scene->systems()
            .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
            .writes<StateMachine>()
            .readsResource<Time>()
            .sendsEvents<StateChanged>();
        scene->world().resource<StateMachineFunctions>().registry = &functions;
        return scene;
    };
    const auto step = [](Scene& scene) {
        scene.time().advance(0.1F, 0.02F);
        scene.run(ecs::Phase::PreUpdate);
        scene.run(ecs::Phase::Update);
    };

    // A guard that saw the player: in Chase when the game is saved.
    gLog.clear();
    gNear = true;
    const std::unique_ptr<Scene> playing = makeScene("guards");
    const ecs::Entity guard = playing->spawn();
    playing->add<StateMachine>(guard);
    playing->add<StateMachineSource>(
        guard, StateMachineSource{.file = assets.load<StateMachineFile>("assets://guard.tfsm")});
    step(*playing);
    step(*playing);
    REQUIRE(playing->world().get<StateMachine>(guard).stateName() == "Chase");
    const Result<std::string> saved = writeScene(playing->world(), SceneSchema::builtIn(),
                                                 {.newId = [] { return u64{7}; }, .assets = &assets});
    REQUIRE(saved.has_value());
    CHECK(saved->find(R"("state": "Chase")") != std::string::npos);

    // Loaded again: the machine waits for its file's definition, then enters Chase, not Idle.
    gLog.clear();
    const std::unique_ptr<Scene> restored = makeScene("guards");
    const Result<SceneLoad> load =
        readScene(restored->world(), SceneSchema::builtIn(), *saved, {.assets = &assets});
    REQUIRE(load.has_value());
    REQUIRE(load->skippedMembers == 0);
    const StateMachine& machine = restored->world().get<StateMachine>(load->entities[0]);
    CHECK(machine.pendingState() == "Chase");
    step(*restored);
    CHECK(machine.stateName() == "Chase");
    CHECK(gLog == std::vector<std::string>{"start run", "follow"});

    // Saved again before it ran, it still names the state it waits for; a bad state is a skipped member.
    ecs::World waiting;
    REQUIRE(readScene(waiting, SceneSchema::builtIn(), *saved, {.assets = &assets}).has_value());
    const Result<std::string> again =
        writeScene(waiting, SceneSchema::builtIn(), {.newId = [] { return u64{7}; }, .assets = &assets});
    REQUIRE(again.has_value());
    CHECK(again->find(R"("state": "Chase")") != std::string::npos);
    ecs::World bad;
    const Result<SceneLoad> wrong = readScene(
        bad, SceneSchema::builtIn(),
        R"({"version": 1, "entities": [{"id": "1", "components": {"StateMachine": {"state": 3}}}]})", {});
    REQUIRE(wrong.has_value());
    CHECK(wrong->skippedMembers == 1);
}
