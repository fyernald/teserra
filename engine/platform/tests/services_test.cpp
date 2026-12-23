// Platform services (ADR-0046, #608): no service does nothing, the fake keeps and records what it is told,
// and a set forwards every call to each service and answers queries from the first that knows.

#include <teserra/platform/services.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::platform;

namespace {

std::vector<std::string> callsOf(const FakeServices& fake) {
    return {fake.calls().begin(), fake.calls().end()};
}

std::vector<ServiceEvent> eventsOf(Services& services) {
    std::vector<ServiceEvent> events;
    services.pollEvents(events);
    return events;
}

} // namespace

TEST_CASE("NullServices: offline, every call does nothing and every query is empty", "[platform][services]") {
    NullServices none;
    Services& services = none;

    services.update();
    services.unlockAchievement("ACH_WIN");
    services.setStat("goblins", 3);
    services.storeStats();
    services.setPresence({.state = "Level 1"});

    CHECK(services.name() == "none");
    CHECK(services.status() == ServiceStatus::Offline);
    CHECK_FALSE(services.user().has_value());
    CHECK(services.deviceKind() == DeviceKind::Desktop);
    CHECK_FALSE(services.isOverlayActive());
    CHECK_FALSE(services.showTextInput({.x = 0, .y = 0, .width = 100, .height = 20}));
    CHECK_FALSE(services.isAchievementUnlocked("ACH_WIN").has_value());
    CHECK_FALSE(services.stat("goblins").has_value());
    CHECK(eventsOf(services).empty());
}

TEST_CASE("FakeServices: keeps achievements, stats and presence, and records each call",
          "[platform][services]") {
    FakeServices fake;
    CHECK(fake.name() == "fake");
    CHECK(fake.status() == ServiceStatus::Connected);
    CHECK(fake.isAchievementUnlocked("ACH_WIN") == false);

    fake.unlockAchievement("ACH_WIN");
    fake.unlockAchievement("ACH_WIN");
    fake.setStat("goblins", 12);
    fake.setStat("distance", 2.5F);
    fake.setStat("goblins", 13);
    const Presence level{.state = "Level 3", .details = "12 goblins left", .partySize = 1, .partyMax = 4};
    fake.setPresence(level);
    fake.storeStats();
    fake.update();

    CHECK(fake.isAchievementUnlocked("ACH_WIN") == true);
    CHECK(fake.unlockedAchievements().size() == 1);
    CHECK(fake.stat("goblins") == StatValue{13});
    CHECK(fake.stat("distance") == StatValue{2.5F});
    CHECK_FALSE(fake.stat("coins").has_value());
    CHECK(fake.presence() == level);
    CHECK(fake.storeCount() == 1);
    CHECK(callsOf(fake) == std::vector<std::string>{"unlockAchievement ACH_WIN", "unlockAchievement ACH_WIN",
                                                    "setStat goblins 12", "setStat distance 2.5",
                                                    "setStat goblins 13", "setPresence Level 3", "storeStats",
                                                    "update"});

    fake.clearAchievement("ACH_WIN");
    fake.clearPresence();
    CHECK(fake.isAchievementUnlocked("ACH_WIN") == false);
    CHECK_FALSE(fake.presence().has_value());

    fake.clearCalls();
    CHECK(fake.calls().empty());
    CHECK(fake.stat("goblins") == StatValue{13});
}

TEST_CASE("FakeServices: reports the overlay and its status once per change", "[platform][services]") {
    FakeServices fake{"store"};

    fake.setOverlayActive(true);
    fake.setOverlayActive(true);
    CHECK(fake.isOverlayActive());
    fake.setStatus(ServiceStatus::Connected);
    fake.setStatus(ServiceStatus::Offline);
    CHECK(eventsOf(fake) == std::vector<ServiceEvent>{
                                OverlayChanged{.active = true},
                                ServiceStatusChanged{.service = "store", .status = ServiceStatus::Offline},
                            });
    CHECK(eventsOf(fake).empty());

    fake.setOverlayActive(false);
    CHECK(eventsOf(fake) == std::vector<ServiceEvent>{OverlayChanged{.active = false}});
}

TEST_CASE("FakeServices: does nothing while offline and keeps what it had", "[platform][services]") {
    FakeServices fake;
    fake.setStat("goblins", 5);
    fake.setStatus(ServiceStatus::Offline);
    fake.clearCalls();

    fake.unlockAchievement("ACH_WIN");
    fake.setStat("goblins", 6);
    fake.setPresence({.state = "Menu"});
    fake.storeStats();
    fake.update();

    CHECK(fake.calls().empty());
    CHECK(fake.isAchievementUnlocked("ACH_WIN") == false);
    CHECK(fake.stat("goblins") == StatValue{5});
    CHECK_FALSE(fake.presence().has_value());
    CHECK(fake.storeCount() == 0);
}

TEST_CASE("FakeServices: user and device are what the test sets", "[platform][services]") {
    FakeServices fake;
    CHECK_FALSE(fake.user().has_value());

    fake.setUser(ServiceUser{.name = "Ada", .id = "76561197960287930"});
    fake.setDeviceKind(DeviceKind::SteamDeck);

    CHECK(fake.user() == ServiceUser{.name = "Ada", .id = "76561197960287930"});
    CHECK(fake.deviceKind() == DeviceKind::SteamDeck);
}

TEST_CASE("ServiceSet: with no services it behaves as NullServices", "[platform][services]") {
    ServiceSet set;
    set.update();
    set.unlockAchievement("ACH_WIN");

    CHECK(set.name() == "set");
    CHECK(set.status() == ServiceStatus::Offline);
    CHECK(set.services().empty());
    CHECK(set.find("fake") == nullptr);
    CHECK_FALSE(set.isAchievementUnlocked("ACH_WIN").has_value());
    CHECK_FALSE(set.user().has_value());
    CHECK(set.deviceKind() == DeviceKind::Desktop);
    CHECK(eventsOf(set).empty());
}

TEST_CASE("ServiceSet: forwards every call to each service in order", "[platform][services]") {
    auto storeOwned = std::make_unique<FakeServices>("store");
    auto chatOwned = std::make_unique<FakeServices>("chat");
    FakeServices& store = *storeOwned;
    FakeServices& chat = *chatOwned;
    ServiceSet set;
    set.add(std::move(storeOwned));
    set.add(nullptr);
    set.add(std::move(chatOwned));

    set.update();
    set.unlockAchievement("ACH_WIN");
    set.clearAchievement("ACH_LOSE");
    set.setStat("goblins", 4);
    set.storeStats();
    set.setPresence({.state = "Level 2"});
    set.clearPresence();

    const std::vector<std::string> expected{"update",
                                            "unlockAchievement ACH_WIN",
                                            "clearAchievement ACH_LOSE",
                                            "setStat goblins 4",
                                            "storeStats",
                                            "setPresence Level 2",
                                            "clearPresence"};
    CHECK(callsOf(store) == expected);
    CHECK(callsOf(chat) == expected);
    CHECK(set.services().size() == 2);
    CHECK(set.find("chat") == &chat);
    CHECK(set.find("store") == &store);
}

TEST_CASE("ServiceSet: a query returns the first answer that is not empty", "[platform][services]") {
    auto none = std::make_unique<NullServices>();
    auto store = std::make_unique<FakeServices>("store");
    store->setStatus(ServiceStatus::Offline);
    store->setUser(ServiceUser{.name = "Ada", .id = "1"});
    auto chat = std::make_unique<FakeServices>("chat");
    chat->setUser(ServiceUser{.name = "ada#0", .id = "2"});
    chat->setStat("goblins", 9);
    chat->setDeviceKind(DeviceKind::SteamDeck);
    chat->setOverlayActive(true);
    ServiceSet set;
    set.add(std::move(none));
    set.add(std::move(store));
    set.add(std::move(chat));

    CHECK(set.status() == ServiceStatus::Connected);
    CHECK(set.user() == ServiceUser{.name = "Ada", .id = "1"});
    CHECK(set.isAchievementUnlocked("ACH_WIN") == false);
    CHECK(set.stat("goblins") == StatValue{9});
    CHECK(set.deviceKind() == DeviceKind::SteamDeck);
    CHECK(set.isOverlayActive());
    CHECK(eventsOf(set) == std::vector<ServiceEvent>{
                               ServiceStatusChanged{.service = "store", .status = ServiceStatus::Offline},
                               OverlayChanged{.active = true},
                           });
}

TEST_CASE("Services: an on-screen keyboard comes from the first service that shows one",
          "[platform][services]") {
    auto chat = std::make_unique<FakeServices>("chat");
    auto store = std::make_unique<FakeServices>("store");
    FakeServices& chatRef = *chat;
    FakeServices& storeRef = *store;
    ServiceSet set;
    set.add(std::move(chat));
    set.add(std::move(store));
    const TextInputRequest field{.x = 40, .y = 300, .width = 400, .height = 32};

    CHECK_FALSE(set.showTextInput(field));
    storeRef.setShowsTextInput(true);
    CHECK(set.showTextInput(field));
    chatRef.setShowsTextInput(true);
    storeRef.clearCalls();
    CHECK(set.showTextInput({.x = 1, .y = 2, .width = 3, .height = 4, .multiline = true}));

    CHECK(callsOf(chatRef).back() == "showTextInput 1 2 3 4 multiline");
    CHECK(storeRef.calls().empty()); // the chat showed one first
}

TEST_CASE("Services: glyphs come from the first service that draws one", "[platform][services][glyphs]") {
    const NullServices none;
    CHECK(none.glyphPath(GamepadButton::South).empty());

    auto first = std::make_unique<FakeServices>("chat");
    auto second = std::make_unique<FakeServices>("store");
    second->setGlyphPath(GamepadButton::South, "/store/a.png");
    second->setGlyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}, "/store/rt.png");
    first->setGlyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}, "/chat/rt.png");
    FakeServices& chat = *first;
    ServiceSet set;
    set.add(std::move(first));
    set.add(std::move(second));
    CHECK(set.glyphPath(GamepadButton::South) == "/store/a.png");
    CHECK(set.glyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}) == "/chat/rt.png");
    CHECK(set.glyphPath(GamepadButton::North).empty());
    chat.setGlyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}, ""); // taken away
    CHECK(set.glyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}) == "/store/rt.png");
}

TEST_CASE("promptGlyph: the glyph of an action's gamepad source while the player is on a gamepad",
          "[platform][services][glyphs]") {
    Input input;
    InputActions actions;
    const ActionId jump = actions.addButton("jump", {Key::Space, GamepadButton::South});
    const ActionId pause = actions.addButton("pause", {Key::Escape});
    FakeServices steam("steam");
    steam.setGlyphPath(GamepadButton::South, "/glyphs/a.png");

    const auto frame = [&](const Event& event) {
        input.beginFrame();
        input.processEvent(event);
        actions.update(input);
    };
    frame(KeyChanged{.key = Key::Space, .down = true, .repeat = false});
    CHECK(promptGlyph(actions, jump, steam).empty()); // on the keyboard: the text prompt
    frame(GamepadConnectionChanged{.gamepad = 0, .connected = true});
    frame(GamepadButtonChanged{.gamepad = 0, .button = GamepadButton::East, .down = true});
    REQUIRE(actions.lastDevice() == InputDevice::Gamepad);
    CHECK(promptGlyph(actions, jump, steam) == "/glyphs/a.png");
    CHECK(promptGlyph(actions, pause, steam).empty()); // no gamepad source
    CHECK(promptGlyph(actions, jump, NullServices{}).empty());
}

TEST_CASE("Services: presence values change their revision only when a value does", "[platform][services]") {
    PresenceValues values;
    CHECK(values.revision() == 0);
    values.set("level", 3);
    values.set("zone", "the Mines");
    CHECK(values.revision() == 2);
    values.set("level", 3); // the same value
    CHECK(values.revision() == 2);
    REQUIRE(values.find("level") != nullptr);
    CHECK(*values.find("level") == "3");
    CHECK(*values.find("zone") == "the Mines");
    values.set("level", -4);
    CHECK(*values.find("level") == "-4");
    values.set("level", 0);
    CHECK(*values.find("level") == "0");
    values.erase("zone");
    values.erase("zone");
    CHECK(values.find("zone") == nullptr);
    CHECK(values.revision() == 5);
}

TEST_CASE("Services: a presence text names values in braces", "[platform][services]") {
    PresenceValues values;
    values.set("level", 3);
    values.set("goblins", 12);

    CHECK(fillPresenceText("Level {level}", values) == "Level 3");
    CHECK(fillPresenceText("{goblins} goblins, level {level}", values) == "12 goblins, level 3");
    CHECK(fillPresenceText("Boss: {boss}", values) == "Boss: "); // never set
    CHECK(fillPresenceText("{{level}} and }}", values) == "{level} and }");
    CHECK(fillPresenceText("an open { brace", values) == "an open { brace");
    CHECK(fillPresenceText("", values).empty());
}
