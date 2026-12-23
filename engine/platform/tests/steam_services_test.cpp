// Steam as a platform service (ADR-0046, #608), against fake_steam_api.cpp: a library with the Steam API's
// flat functions, loaded like the real one. The engine starts Steam, waits for the player's stats before it
// writes any, reads the overlay from manual dispatch and shuts Steam down. Setting the app id in the
// environment is tested per OS (environment_*_test.cpp).

#include <teserra/platform/steam_services.hpp>

#include <teserra/platform/dynamic_library.hpp>
#include <teserra/platform/file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::platform;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr i32 kOverlayActivated = 331;
constexpr i32 kStatsReceived = 1101;

std::string besideTests(std::string_view fileName) {
    NativeFileSystem fileSystem;
    const Result<std::string> directory = fileSystem.executableDirectory();
    REQUIRE(directory.has_value());
    return *directory + "/" + std::string(fileName);
}

// The fake library, opened a second time to reach its test controls. It is the same loaded library as the
// one the service opens, so both see one state.
class FakeSteam {
public:
    explicit FakeSteam(i32 initResult = 0, bool deck = false) {
        Result<DynamicLibrary> library = DynamicLibrary::open(path());
        REQUIRE(library.has_value());
        m_library = std::move(*library);
        function<void(i32, bool)>("fakeSteamReset")(initResult, deck);
    }

    static std::string path() { return besideTests(TESERRA_TEST_STEAM_LIBRARY_NAME); }

    [[nodiscard]] std::vector<std::string> calls() const {
        const i32 count = function<i32()>("fakeSteamCallCount")();
        std::vector<std::string> calls;
        calls.reserve(static_cast<usize>(count));
        for (i32 index = 0; index < count; ++index) {
            calls.emplace_back(function<const char*(i32)>("fakeSteamCall")(index));
        }
        return calls;
    }

    void queueCallback(i32 id, std::span<const u8> data) const {
        function<void(i32, const u8*, i32)>("fakeSteamQueueCallback")(id, data.data(),
                                                                      static_cast<i32>(data.size()));
    }

    void queueStatsReceived(i32 result) const {
        std::array<u8, 24> data{}; // UserStatsReceived_t: game id, then EResult at byte 8
        data[8] = static_cast<u8>(result);
        queueCallback(kStatsReceived, data);
    }

    void connectController(bool connected) const {
        function<void(bool)>("fakeSteamConnectController")(connected);
    }

    void queueOverlay(bool active) const {
        const std::array<u8, 16> data{static_cast<u8>(active ? 1 : 0)};
        queueCallback(kOverlayActivated, data);
    }

private:
    template <typename Function>
    [[nodiscard]] Function* function(std::string_view name) const {
        const Result<Function*> found = m_library.function<Function>(name);
        REQUIRE(found.has_value());
        return *found;
    }

    DynamicLibrary m_library;
};

std::unique_ptr<Services> openOrFail(u32 appId = 0) {
    Result<std::unique_ptr<Services>> steam =
        openSteamServices({.libraryPath = FakeSteam::path(), .appId = appId});
    REQUIRE(steam.has_value());
    return std::move(*steam);
}

std::vector<ServiceEvent> eventsOf(Services& services) {
    std::vector<ServiceEvent> events;
    services.pollEvents(events);
    return events;
}

} // namespace

TEST_CASE("Steam: the library's file name is the one the SDK ships for this OS",
          "[platform][services][steam]") {
    const std::string_view name = steamLibraryFileName();
    CHECK((name == "steam_api64.dll" || name == "libsteam_api.so"));
}

TEST_CASE("Steam: starts with an app id, and shuts down when destroyed", "[platform][services][steam]") {
    const FakeSteam fake;
    {
        const std::unique_ptr<Services> steam = openOrFail(480);
        CHECK(steam->name() == "steam");
        CHECK(steam->status() == ServiceStatus::Connected);
        CHECK(fake.calls() ==
              std::vector<std::string>{"InitFlat", "ManualDispatch_Init", "RequestCurrentStats"});
    }
    CHECK(fake.calls().back() == "Shutdown");
}

TEST_CASE("Steam: a write waits until the player's stats have come", "[platform][services][steam]") {
    const FakeSteam fake;
    const std::unique_ptr<Services> steam = openOrFail();

    steam->unlockAchievement("ACH_WIN");
    steam->setStat("goblins", 12);
    steam->setStat("distance", 2.5F);
    steam->storeStats();
    CHECK_FALSE(steam->isAchievementUnlocked("ACH_WIN").has_value());
    CHECK_FALSE(steam->stat("goblins").has_value());
    CHECK(fake.calls().size() == 3);

    fake.queueStatsReceived(1);
    steam->update();

    const std::vector<std::string> calls = fake.calls();
    CHECK(std::vector<std::string>(calls.begin() + 3, calls.end()) ==
          std::vector<std::string>{"RunFrame", "SetAchievement ACH_WIN", "SetStatInt32 goblins 12",
                                   "SetStatFloat distance 2.500000", "StoreStats", "FreeLastCallback"});
    CHECK(steam->isAchievementUnlocked("ACH_WIN") == true);
    CHECK(steam->stat("goblins") == StatValue{12});
    CHECK(steam->stat("distance") == StatValue{2.5F});
    CHECK_FALSE(steam->stat("coins").has_value());
    CHECK_FALSE(steam->isAchievementUnlocked("ACH_NONE").has_value());

    steam->clearAchievement("ACH_WIN");
    CHECK(steam->isAchievementUnlocked("ACH_WIN") == false);
}

TEST_CASE("Steam: stats that fail to come keep the writes waiting", "[platform][services][steam]") {
    const FakeSteam fake;
    const std::unique_ptr<Services> steam = openOrFail();

    steam->unlockAchievement("ACH_WIN");
    fake.queueStatsReceived(2);
    steam->update();

    CHECK(steam->isAchievementUnlocked("ACH_WIN") == std::nullopt);
    for (const std::string& call : fake.calls()) {
        CHECK_THAT(call, !ContainsSubstring("SetAchievement"));
    }
}

TEST_CASE("Steam: reports the overlay once per change", "[platform][services][steam]") {
    const FakeSteam fake;
    const std::unique_ptr<Services> steam = openOrFail();

    fake.queueOverlay(true);
    fake.queueOverlay(true);
    steam->update();
    CHECK(steam->isOverlayActive());
    fake.queueOverlay(false);
    steam->update();

    CHECK_FALSE(steam->isOverlayActive());
    CHECK(eventsOf(*steam) ==
          std::vector<ServiceEvent>{OverlayChanged{.active = true}, OverlayChanged{.active = false}});
}

TEST_CASE("Steam: the player, the device and the presence", "[platform][services][steam]") {
    const FakeSteam fake{0, true};
    const std::unique_ptr<Services> steam = openOrFail();

    CHECK(steam->user() == ServiceUser{.name = "Ada", .id = "76561197960287930"});
    CHECK(steam->deviceKind() == DeviceKind::SteamDeck);
    CHECK(steam->showTextInput({.x = 10, .y = 20, .width = 300, .height = 40}));
    CHECK(steam->showTextInput({.x = 1, .y = 2, .width = 3, .height = 4, .multiline = true}));
    const std::vector<std::string> shown = fake.calls();
    CHECK(std::vector<std::string>(shown.end() - 2, shown.end()) ==
          std::vector<std::string>{"ShowFloatingGamepadTextInput 0 10 20 300 40",
                                   "ShowFloatingGamepadTextInput 1 1 2 3 4"});

    steam->setPresence({.state = "Level 3", .details = "12 goblins left"});
    steam->setPresence({.state = "Menu"});
    steam->clearPresence();
    const std::vector<std::string> calls = fake.calls();
    CHECK(std::vector<std::string>(calls.end() - 3, calls.end()) ==
          std::vector<std::string>{"SetRichPresence status=Level 3 - 12 goblins left",
                                   "SetRichPresence status=Menu", "ClearRichPresence"});
}

TEST_CASE("Steam: glyphs come from Steam Input for the first controller, by the Xbox input of each source",
          "[platform][services][steam]") {
    const FakeSteam fake;
    const std::unique_ptr<Services> steam = openOrFail();
    // No controller yet: nothing to draw.
    steam->update();
    CHECK(steam->glyphPath(GamepadButton::South).empty());

    fake.connectController(true);
    steam->update();
    CHECK(steam->glyphPath(GamepadButton::South) == "/glyphs/100.png"); // A
    CHECK(steam->glyphPath(GamepadButton::Start) == "/glyphs/106.png"); // Menu
    CHECK(steam->glyphPath(GamepadButton::DpadLeft) == "/glyphs/126.png");
    CHECK(steam->glyphPath(AxisHalf{.axis = GamepadAxis::RightTrigger}) == "/glyphs/110.png");
    CHECK(steam->glyphPath(AxisHalf{.axis = GamepadAxis::LeftY, .positive = true}) == "/glyphs/114.png");
    CHECK(steam->glyphPath(AxisHalf{.axis = GamepadAxis::RightX, .positive = false}) == "/glyphs/122.png");
    // What Steam Input has no glyph for, and what is not a gamepad's.
    CHECK(steam->glyphPath(GamepadButton::Guide).empty());
    CHECK(steam->glyphPath(AxisHalf{.axis = GamepadAxis::LeftTrigger, .positive = false}).empty());
    CHECK(steam->glyphPath(Key::Space).empty());
    CHECK(steam->glyphPath(MouseButton::Left).empty());

    fake.connectController(false);
    steam->update();
    CHECK(steam->glyphPath(GamepadButton::South).empty());
}

TEST_CASE("Steam: a Steam that does not start is an error with its reason", "[platform][services][steam]") {
    const FakeSteam fake{2};

    const Result<std::unique_ptr<Services>> steam = openSteamServices({.libraryPath = FakeSteam::path()});

    REQUIRE_FALSE(steam.has_value());
    CHECK(steam.error().code == ErrorCode::DeviceFailure);
    CHECK_THAT(steam.error().message, ContainsSubstring("Steam is not running"));
    CHECK(fake.calls() == std::vector<std::string>{"InitFlat"});
}

TEST_CASE("Steam: no library, or a library without the Steam API, is an error",
          "[platform][services][steam]") {
    const Result<std::unique_ptr<Services>> missing =
        openSteamServices({.libraryPath = besideTests("no_such_steam_api.so")});
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);

    const Result<std::unique_ptr<Services>> other =
        openSteamServices({.libraryPath = besideTests(TESERRA_TEST_LIBRARY_NAME)});
    REQUIRE_FALSE(other.has_value());
    CHECK(other.error().code == ErrorCode::Unsupported);
    CHECK_THAT(other.error().message, ContainsSubstring("SteamAPI_InitFlat"));
}
