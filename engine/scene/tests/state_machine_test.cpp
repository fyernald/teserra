// State machines (#680): states and transitions as data, plain functions as callbacks, and a machine that
// ends with its entity.

#include <teserra/scene/state_machine.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// The callbacks are plain functions, so the test keeps what they did in a file-level log.
std::vector<std::string> gLog;
bool gAlarm = false;

void enterIdle(StateContext&) {
    gLog.emplace_back("enter idle");
}
void exitIdle(StateContext&) {
    gLog.emplace_back("exit idle");
}
void updateIdle(StateContext&) {
    gLog.emplace_back("update idle");
}
void enterChase(StateContext&) {
    gLog.emplace_back("enter chase");
}
void exitChase(StateContext&) {
    gLog.emplace_back("exit chase");
}
void updateChase(StateContext&) {
    gLog.emplace_back("update chase");
}
void enterAttack(StateContext&) {
    gLog.emplace_back("enter attack");
}

bool idleLongEnough(const StateContext& context) {
    return context.machine.timeInState() >= 1.0F;
}
bool chaseLongEnough(const StateContext& context) {
    return context.machine.timeInState() >= 0.5F;
}
bool alarm(const StateContext&) {
    return gAlarm;
}
bool always(const StateContext&) {
    return true;
}

enum Enemy : u8 {
    Idle,
    Chase,
    Attack
};

std::shared_ptr<StateMachineDef> enemyDef() {
    auto def = std::make_shared<StateMachineDef>();
    def->addState("Idle", {.onEnter = enterIdle, .onUpdate = updateIdle, .onExit = exitIdle});
    def->addState("Chase", {.onEnter = enterChase, .onUpdate = updateChase, .onExit = exitChase});
    def->addState("Attack", {.onEnter = enterAttack});
    def->addTransition(Idle, Chase, idleLongEnough);
    def->addTransition(Chase, Attack, chaseLongEnough);
    def->addTransition(kAnyState, Idle, alarm);
    return def;
}

struct Level {
    Level() {
        gLog.clear();
        gAlarm = false;
        scene.systems()
            .add(ecs::Phase::Update, "state_machines", stateMachineSystem)
            .writes<StateMachine>()
            .readsResource<Time>()
            .sendsEvents<StateChanged>();
    }

    // One Update of `seconds`; the state changes it made.
    std::vector<StateChanged> step(f32 seconds) {
        auto& events = scene.world().resource<ecs::Events<StateChanged>>();
        ecs::EventCursor cursor = events.latest();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
        std::vector<StateChanged> changes;
        events.read(cursor, [&](const StateChanged& change) { changes.push_back(change); });
        return changes;
    }

    Scene scene{"states"};
};

} // namespace

TEST_CASE("StateMachineDef: states are numbered in the order they are added, and found by name",
          "[scene][state_machine]") {
    const std::shared_ptr<StateMachineDef> def = enemyDef();
    CHECK(def->stateCount() == 3);
    CHECK(def->find("Chase") == Chase);
    CHECK(def->find("Nope") == kAnyState);
    CHECK(def->name(Attack) == "Attack");
    CHECK(def->name(7).empty());
    CHECK(def->transitions().size() == 3);
}

TEST_CASE("stateMachineSystem: the first state is entered on the first frame and updated",
          "[scene][state_machine]") {
    Level level;
    const ecs::Entity enemy = level.scene.spawn();
    level.scene.add<StateMachine>(enemy, StateMachine{enemyDef()});
    const StateMachine& machine = level.scene.world().get<StateMachine>(enemy);
    CHECK(machine.state() == kAnyState);

    const std::vector<StateChanged> changes = level.step(0.25F);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].entity == enemy);
    CHECK(changes[0].from == kAnyState);
    CHECK(changes[0].to == Idle);
    CHECK(machine.stateName() == "Idle");
    CHECK(gLog == std::vector<std::string>{"enter idle", "update idle"});
    CHECK(machine.timeInState() == Approx(0.25F));
    CHECK(level.step(0.25F).empty());
    CHECK(machine.timeInState() == Approx(0.5F));
}

TEST_CASE("stateMachineSystem: a transition exits, enters and starts the time over",
          "[scene][state_machine]") {
    Level level;
    const ecs::Entity enemy = level.scene.spawn();
    level.scene.add<StateMachine>(enemy, StateMachine{enemyDef()});
    const StateMachine& machine = level.scene.world().get<StateMachine>(enemy);
    static_cast<void>(level.step(0.6F)); // idle
    gLog.clear();
    static_cast<void>(level.step(0.6F)); // 1.2 s in idle at the end: the condition holds on the next frame
    CHECK(machine.state() == Idle);
    gLog.clear();
    const std::vector<StateChanged> changes = level.step(0.1F);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].from == Idle);
    CHECK(changes[0].to == Chase);
    CHECK(gLog == std::vector<std::string>{"exit idle", "enter chase", "update chase"});
    CHECK(machine.timeInState() == Approx(0.1F)); // counted from the entry
}

TEST_CASE("stateMachineSystem: the transitions of a state come before the any-state ones, in a chain",
          "[scene][state_machine]") {
    Level level;
    const ecs::Entity enemy = level.scene.spawn();
    level.scene.add<StateMachine>(enemy, StateMachine{enemyDef(), Chase});
    const StateMachine& machine = level.scene.world().get<StateMachine>(enemy);
    static_cast<void>(level.step(0.6F)); // enters chase and stays: 0.6 s in it at the end
    CHECK(machine.state() == Chase);
    gAlarm = true;
    // Chase's own transition (to attack) is tested before the any-state alarm; once in attack, which has none
    // of its own, the alarm takes it to idle, in the same frame.
    const std::vector<StateChanged> changes = level.step(0.1F);
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].to == Attack);
    CHECK(changes[1].from == Attack);
    CHECK(changes[1].to == Idle);
    CHECK(machine.state() == Idle);
}

TEST_CASE("stateMachineSystem: two states that lead to each other stop at the bound",
          "[scene][state_machine]") {
    Level level;
    auto def = std::make_shared<StateMachineDef>();
    def->addState("A", {.onEnter = enterIdle});
    def->addState("B", {.onEnter = enterChase});
    def->addTransition(0, 1, always);
    def->addTransition(1, 0, always);
    const ecs::Entity ping = level.scene.spawn();
    level.scene.add<StateMachine>(ping, StateMachine{def});
    const std::vector<StateChanged> changes = level.step(0.1F);
    CHECK(changes.size() == kMaxStateChangesPerFrame);
    CHECK(level.step(0.1F).size() == kMaxStateChangesPerFrame); // and goes on next frame
}

TEST_CASE("StateMachine::request enters a state before the conditions are tested", "[scene][state_machine]") {
    Level level;
    const ecs::Entity enemy = level.scene.spawn();
    level.scene.add<StateMachine>(enemy, StateMachine{enemyDef()});
    StateMachine& machine = level.scene.world().get<StateMachine>(enemy);
    static_cast<void>(level.step(0.1F));
    CHECK_FALSE(machine.hasRequest());
    machine.request(Attack);
    CHECK(machine.hasRequest());
    gLog.clear();
    const std::vector<StateChanged> changes = level.step(0.1F);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].to == Attack);
    CHECK(gLog == std::vector<std::string>{"exit idle", "enter attack"});
    machine.request(Attack); // the same state: starts over
    gLog.clear();
    static_cast<void>(level.step(0.1F));
    CHECK(gLog == std::vector<std::string>{"enter attack"});
    CHECK(machine.timeInState() == Approx(0.1F));

    const test::LogCapture logs;
    machine.request(99); // not a state: ignored with a warning
    CHECK(level.step(0.1F).empty());
    CHECK(machine.state() == Attack);
}

namespace {

void destroySelf(StateContext& context) {
    gLog.emplace_back("destroy self");
    context.system.commands().destroy(context.entity);
}
void noteUpdate(StateContext&) {
    gLog.emplace_back("update");
}

} // namespace

TEST_CASE("stateMachineSystem: an entity destroyed by a callback leaves no pending call",
          "[scene][state_machine]") {
    Level level;
    auto def = std::make_shared<StateMachineDef>();
    def->addState("Doomed", {.onEnter = destroySelf, .onUpdate = noteUpdate});
    const ecs::Entity doomed = level.scene.spawn();
    level.scene.add<StateMachine>(doomed, StateMachine{def});
    static_cast<void>(level.step(0.1F));
    CHECK_FALSE(level.scene.world().isAlive(doomed));
    const usize calls = gLog.size();
    static_cast<void>(level.step(0.1F));
    static_cast<void>(level.step(0.1F));
    CHECK(gLog.size() == calls); // nothing runs for it any more
}

TEST_CASE("stateMachineSystem: entities share a definition and each has its own state",
          "[scene][state_machine]") {
    Level level;
    const std::shared_ptr<StateMachineDef> def = enemyDef();
    const ecs::Entity first = level.scene.spawn();
    const ecs::Entity second = level.scene.spawn();
    level.scene.add<StateMachine>(first, StateMachine{def});
    level.scene.add<StateMachine>(second, StateMachine{def, Chase});
    static_cast<void>(level.step(0.2F));
    CHECK(level.scene.world().get<StateMachine>(first).state() == Idle);
    CHECK(level.scene.world().get<StateMachine>(second).state() == Chase);
    CHECK(def.use_count() >= 3); // the definition is shared, not copied
}

TEST_CASE("stateMachineSystem: a machine without a definition does nothing", "[scene][state_machine]") {
    Level level;
    const ecs::Entity bare = level.scene.spawn();
    level.scene.add<StateMachine>(bare);
    CHECK(level.step(0.1F).empty());
    CHECK(level.scene.world().get<StateMachine>(bare).stateName().empty());
}
