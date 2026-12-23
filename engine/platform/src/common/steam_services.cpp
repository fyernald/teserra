// Steam as a platform service (ADR-0046): the library is opened with DynamicLibrary, its flat C functions are
// resolved once (steam_api.hpp), and callbacks are read by manual dispatch in update(), so there is no
// Steamworks header, no callback class and no static object in the engine.

#include <teserra/platform/steam_services.hpp>

#include <teserra/core/log.hpp>

#include "common/environment_os.hpp"
#include "common/steam_api.hpp"

#include <array>
#include <cstring>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace teserra::platform {

namespace steam {

namespace {

// Sets `target` to the function `name` of `library`, or fails naming it.
template <typename Function>
Result<void> require(const DynamicLibrary& library, std::string_view name, Function*& target) {
    const Result<Function*> found = library.function<Function>(name);
    if (!found.has_value()) {
        return fail(ErrorCode::Unsupported, Module::Platform, "it has no function '{}'", name);
    }
    target = *found;
    return {};
}

// Sets `target` to the first of `names` that `library` has, or fails naming the newest.
template <typename Function>
Result<void> requireAny(const DynamicLibrary& library, std::span<const std::string_view> names,
                        Function*& target) {
    for (const std::string_view name : names) {
        if (const Result<Function*> found = library.function<Function>(name); found.has_value()) {
            target = *found;
            return {};
        }
    }
    return fail(ErrorCode::Unsupported, Module::Platform,
                "it has no function '{}' nor an older version of it", names.front());
}

// Sets `target` to the function `name` of `library` if it has one; leaves it null otherwise.
template <typename Function>
void optional(const DynamicLibrary& library, std::string_view name, Function*& target) {
    if (const Result<Function*> found = library.function<Function>(name); found.has_value()) {
        target = *found;
    }
}

} // namespace

Result<Api> loadApi(const DynamicLibrary& library) {
    Api api;
    TESERRA_TRY(require(library, "SteamAPI_InitFlat", api.initFlat));
    TESERRA_TRY(require(library, "SteamAPI_Shutdown", api.shutdown));
    TESERRA_TRY(require(library, "SteamAPI_GetHSteamPipe", api.pipe));
    TESERRA_TRY(require(library, "SteamAPI_ManualDispatch_Init", api.dispatchInit));
    TESERRA_TRY(require(library, "SteamAPI_ManualDispatch_RunFrame", api.dispatchRunFrame));
    TESERRA_TRY(require(library, "SteamAPI_ManualDispatch_GetNextCallback", api.dispatchNext));
    TESERRA_TRY(require(library, "SteamAPI_ManualDispatch_FreeLastCallback", api.dispatchFree));

    TESERRA_TRY(requireAny(library, kUserStatsAccessors, api.userStats));
    TESERRA_TRY(requireAny(library, kFriendsAccessors, api.friends));
    TESERRA_TRY(requireAny(library, kUserAccessors, api.user));
    TESERRA_TRY(requireAny(library, kUtilsAccessors, api.utils));

    optional(library, "SteamAPI_ISteamUserStats_RequestCurrentStats", api.requestCurrentStats);
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_SetAchievement", api.setAchievement));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_ClearAchievement", api.clearAchievement));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_GetAchievement", api.getAchievement));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_SetStatInt32", api.setStatInt32));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_SetStatFloat", api.setStatFloat));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_GetStatInt32", api.getStatInt32));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_GetStatFloat", api.getStatFloat));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUserStats_StoreStats", api.storeStats));

    TESERRA_TRY(require(library, "SteamAPI_ISteamFriends_GetPersonaName", api.personaName));
    TESERRA_TRY(require(library, "SteamAPI_ISteamFriends_SetRichPresence", api.setRichPresence));
    TESERRA_TRY(require(library, "SteamAPI_ISteamFriends_ClearRichPresence", api.clearRichPresence));
    TESERRA_TRY(require(library, "SteamAPI_ISteamUser_GetSteamID", api.steamId));
    optional(library, "SteamAPI_ISteamUtils_IsSteamRunningOnSteamDeck", api.runningOnSteamDeck);
    optional(library, "SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput", api.showFloatingTextInput);

    // Steam Input is used only for glyphs: all of its functions, or none of them.
    Api input = api;
    if (requireAny(library, kInputAccessors, input.input).has_value() &&
        require(library, "SteamAPI_ISteamInput_Init", input.inputInit).has_value() &&
        require(library, "SteamAPI_ISteamInput_Shutdown", input.inputShutdown).has_value() &&
        require(library, "SteamAPI_ISteamInput_RunFrame", input.inputRunFrame).has_value() &&
        require(library, "SteamAPI_ISteamInput_GetConnectedControllers", input.connectedControllers)
            .has_value() &&
        require(library, "SteamAPI_ISteamInput_GetActionOriginFromXboxOrigin", input.originFromXbox)
            .has_value() &&
        require(library, "SteamAPI_ISteamInput_GetGlyphPNGForActionOrigin", input.glyphPng).has_value()) {
        return input;
    }
    return api;
}

} // namespace steam

namespace {

// The interfaces of a started Steam, from the accessors.
struct SteamInterfaces {
    void* userStats = nullptr;
    void* friends = nullptr;
    void* user = nullptr;
    void* utils = nullptr;
    void* input = nullptr; // null without Steam Input, or when it did not start
};

// The Xbox input that Steam Input turns into `source` on the player's controller; none for a key, a mouse
// button, the guide button and the negative half of a trigger.
std::optional<steam::XboxOrigin> xboxOrigin(const ActionSource& source) {
    using steam::XboxOrigin;
    if (const GamepadButton* const button = std::get_if<GamepadButton>(&source)) {
        switch (*button) {
            case GamepadButton::South:
                return XboxOrigin::A;
            case GamepadButton::East:
                return XboxOrigin::B;
            case GamepadButton::West:
                return XboxOrigin::X;
            case GamepadButton::North:
                return XboxOrigin::Y;
            case GamepadButton::LeftBumper:
                return XboxOrigin::LeftBumper;
            case GamepadButton::RightBumper:
                return XboxOrigin::RightBumper;
            case GamepadButton::Back:
                return XboxOrigin::View;
            case GamepadButton::Start:
                return XboxOrigin::Menu;
            case GamepadButton::Guide:
                return std::nullopt;
            case GamepadButton::LeftStick:
                return XboxOrigin::LeftStickClick;
            case GamepadButton::RightStick:
                return XboxOrigin::RightStickClick;
            case GamepadButton::DpadUp:
                return XboxOrigin::DpadNorth;
            case GamepadButton::DpadRight:
                return XboxOrigin::DpadEast;
            case GamepadButton::DpadDown:
                return XboxOrigin::DpadSouth;
            case GamepadButton::DpadLeft:
                return XboxOrigin::DpadWest;
        }
        return std::nullopt;
    }
    if (const AxisHalf* const half = std::get_if<AxisHalf>(&source)) {
        const bool up = half->positive; // +Y is up, +X right (ADR-0024)
        switch (half->axis) {
            case GamepadAxis::LeftX:
                return up ? XboxOrigin::LeftStickEast : XboxOrigin::LeftStickWest;
            case GamepadAxis::LeftY:
                return up ? XboxOrigin::LeftStickNorth : XboxOrigin::LeftStickSouth;
            case GamepadAxis::RightX:
                return up ? XboxOrigin::RightStickEast : XboxOrigin::RightStickWest;
            case GamepadAxis::RightY:
                return up ? XboxOrigin::RightStickNorth : XboxOrigin::RightStickSouth;
            case GamepadAxis::LeftTrigger:
                return up ? std::optional{XboxOrigin::LeftTriggerPull} : std::nullopt;
            case GamepadAxis::RightTrigger:
                return up ? std::optional{XboxOrigin::RightTriggerPull} : std::nullopt;
        }
    }
    return std::nullopt;
}

// The text Steam shows as the rich presence `status`: the presence's two lines.
std::string statusText(const Presence& presence) {
    if (presence.details.empty()) {
        return presence.state;
    }
    if (presence.state.empty()) {
        return presence.details;
    }
    return std::format("{} - {}", presence.state, presence.details);
}

class SteamServices final : public Services {
public:
    SteamServices(DynamicLibrary library, const steam::Api& api, const SteamInterfaces& interfaces)
        : m_library(std::move(library)),
          m_api(api),
          m_interfaces(interfaces),
          m_pipe(api.pipe()),
          m_statsReady(api.requestCurrentStats == nullptr) {
        m_api.dispatchInit();
        if (m_api.requestCurrentStats != nullptr) {
            m_api.requestCurrentStats(m_interfaces.userStats);
        }
        // Run explicitly in update(): manual dispatch never runs Steam's own callbacks, which would.
        if (m_interfaces.input != nullptr && !m_api.inputInit(m_interfaces.input, true)) {
            m_interfaces.input = nullptr;
        }
    }

    ~SteamServices() override {
        if (m_interfaces.input != nullptr) {
            static_cast<void>(m_api.inputShutdown(m_interfaces.input));
        }
        m_api.shutdown();
    }

    SteamServices(const SteamServices&) = delete;
    SteamServices& operator=(const SteamServices&) = delete;
    SteamServices(SteamServices&&) = delete;
    SteamServices& operator=(SteamServices&&) = delete;

    [[nodiscard]] std::string_view name() const override { return "steam"; }
    [[nodiscard]] ServiceStatus status() const override { return ServiceStatus::Connected; }

    void update() override {
        if (m_interfaces.input != nullptr) {
            m_api.inputRunFrame(m_interfaces.input, true);
            const i32 count = m_api.connectedControllers(m_interfaces.input, m_controllers.data());
            m_controller = count > 0 ? m_controllers[0] : steam::InputHandle{0};
        }
        m_api.dispatchRunFrame(m_pipe);
        steam::CallbackMessage message;
        while (m_api.dispatchNext(m_pipe, &message)) {
            handle(message);
            m_api.dispatchFree(m_pipe);
        }
    }

    void pollEvents(std::vector<ServiceEvent>& events) override {
        events.insert(events.end(), m_pending.begin(), m_pending.end());
        m_pending.clear();
    }

    [[nodiscard]] std::optional<ServiceUser> user() const override {
        const char* const name = m_api.personaName(m_interfaces.friends);
        return ServiceUser{.name = name != nullptr ? name : "",
                           .id = std::to_string(m_api.steamId(m_interfaces.user))};
    }

    [[nodiscard]] DeviceKind deviceKind() const override {
        const bool deck = m_api.runningOnSteamDeck != nullptr && m_api.runningOnSteamDeck(m_interfaces.utils);
        return deck ? DeviceKind::SteamDeck : DeviceKind::Desktop;
    }

    [[nodiscard]] bool isOverlayActive() const override { return m_overlayActive; }

    bool showTextInput(const TextInputRequest& request) override {
        // Steam shows it on a Steam Deck and in Big Picture, and says no elsewhere.
        if (m_api.showFloatingTextInput == nullptr) {
            return false;
        }
        const i32 mode = request.multiline ? steam::kTextInputMultipleLines : steam::kTextInputSingleLine;
        return m_api.showFloatingTextInput(m_interfaces.utils, mode, request.x, request.y, request.width,
                                           request.height);
    }

    [[nodiscard]] std::string glyphPath(const ActionSource& source) const override {
        const std::optional<steam::XboxOrigin> xbox = xboxOrigin(source);
        if (m_interfaces.input == nullptr || m_controller == 0 || !xbox) {
            return {};
        }
        const i32 origin = m_api.originFromXbox(m_interfaces.input, m_controller, static_cast<i32>(*xbox));
        const char* const path = m_api.glyphPng(m_interfaces.input, origin, steam::kGlyphMedium, 0);
        return path != nullptr ? std::string(path) : std::string{};
    }

    void unlockAchievement(std::string_view id) override {
        whenStatsReady(
            [this, key = std::string(id)] { m_api.setAchievement(m_interfaces.userStats, key.c_str()); });
    }

    void clearAchievement(std::string_view id) override {
        whenStatsReady(
            [this, key = std::string(id)] { m_api.clearAchievement(m_interfaces.userStats, key.c_str()); });
    }

    [[nodiscard]] std::optional<bool> isAchievementUnlocked(std::string_view id) const override {
        bool achieved = false;
        if (!m_statsReady ||
            !m_api.getAchievement(m_interfaces.userStats, std::string(id).c_str(), &achieved)) {
            return std::nullopt;
        }
        return achieved;
    }

    void setStat(std::string_view id, StatValue value) override {
        whenStatsReady([this, key = std::string(id), value] {
            if (const i32* const whole = std::get_if<i32>(&value)) {
                m_api.setStatInt32(m_interfaces.userStats, key.c_str(), *whole);
            } else {
                m_api.setStatFloat(m_interfaces.userStats, key.c_str(), std::get<f32>(value));
            }
        });
    }

    [[nodiscard]] std::optional<StatValue> stat(std::string_view id) const override {
        if (!m_statsReady) {
            return std::nullopt;
        }
        const std::string key(id);
        if (i32 whole = 0; m_api.getStatInt32(m_interfaces.userStats, key.c_str(), &whole)) {
            return StatValue{whole};
        }
        if (f32 number = 0.0F; m_api.getStatFloat(m_interfaces.userStats, key.c_str(), &number)) {
            return StatValue{number};
        }
        return std::nullopt;
    }

    void storeStats() override {
        whenStatsReady([this] { m_api.storeStats(m_interfaces.userStats); });
    }

    void setPresence(const Presence& presence) override {
        m_api.setRichPresence(m_interfaces.friends, "status", statusText(presence).c_str());
    }

    void clearPresence() override { m_api.clearRichPresence(m_interfaces.friends); }

private:
    // Runs `write` now if Steam has sent the player's stats, or once it has: writes before then fail in
    // Steam.
    void whenStatsReady(std::function<void()> write) {
        if (m_statsReady) {
            write();
        } else {
            m_waiting.push_back(std::move(write));
        }
    }

    void handle(const steam::CallbackMessage& message) {
        const std::span<const u8> data(
            message.data, message.data != nullptr && message.size > 0 ? static_cast<usize>(message.size) : 0);
        if (message.id == steam::kGameOverlayActivated && !data.empty()) {
            const bool active = data[0] != 0;
            if (active != m_overlayActive) {
                m_overlayActive = active;
                m_pending.emplace_back(OverlayChanged{.active = active});
            }
        } else if (message.id == steam::kUserStatsReceived && data.size() >= 12 && !m_statsReady) {
            i32 result = 0;
            std::memcpy(&result, data.subspan(8, sizeof(result)).data(), sizeof(result));
            if (result != steam::kResultOk) {
                TESERRA_LOG_WARN(LogCategory::Platform, "Steam did not send the player's stats (EResult {})",
                                 result);
                return;
            }
            m_statsReady = true;
            for (const std::function<void()>& write : std::exchange(m_waiting, {})) {
                write();
            }
        }
    }

    DynamicLibrary m_library; // first, so that it is unloaded after everything that calls into it
    steam::Api m_api;
    SteamInterfaces m_interfaces;
    steam::Handle m_pipe = 0;
    bool m_statsReady = false;
    bool m_overlayActive = false;
    // The controllers Steam Input saw at the last update(); glyphs are those of the first.
    std::array<steam::InputHandle, steam::kMaxControllers> m_controllers{};
    steam::InputHandle m_controller = 0;
    std::vector<std::function<void()>> m_waiting;
    std::vector<ServiceEvent> m_pending;
};

} // namespace

std::string_view steamLibraryFileName() noexcept {
    return TESERRA_STEAM_LIBRARY_NAME; // chosen per OS in CMakeLists.txt
}

Result<std::unique_ptr<Services>> openSteamServices(const SteamServicesDesc& desc) {
    TESERRA_TRY_ASSIGN(DynamicLibrary library, DynamicLibrary::open(desc.libraryPath));
    const Result<steam::Api> loaded = steam::loadApi(library);
    if (!loaded.has_value()) {
        return fail(ErrorCode::Unsupported, Module::Platform, "Cannot use the Steam library '{}': {}",
                    desc.libraryPath, loaded.error().message);
    }
    const steam::Api& api = *loaded;

    if (desc.appId != 0) {
        const std::string appId = std::to_string(desc.appId);
        TESERRA_TRY(setEnvironmentVariable("SteamAppId", appId));
        TESERRA_TRY(setEnvironmentVariable("SteamGameId", appId));
    }

    std::array<char, steam::kErrorMessageSize> reason{};
    if (const i32 result = api.initFlat(reason.data()); result != steam::kInitOk) {
        reason.back() = '\0';
        return fail(ErrorCode::DeviceFailure, Module::Platform, "Steam did not start (result {}): {}", result,
                    reason.data());
    }

    const SteamInterfaces interfaces{.userStats = api.userStats(),
                                     .friends = api.friends(),
                                     .user = api.user(),
                                     .utils = api.utils(),
                                     .input = api.input != nullptr ? api.input() : nullptr};
    if (interfaces.userStats == nullptr || interfaces.friends == nullptr || interfaces.user == nullptr ||
        interfaces.utils == nullptr) {
        api.shutdown();
        return fail(
            ErrorCode::Unsupported, Module::Platform,
            "Cannot use the Steam library '{}': it started but did not give every interface the engine "
            "uses",
            desc.libraryPath);
    }
    TESERRA_LOG_INFO(LogCategory::Platform, "Steam started from '{}'", desc.libraryPath);
    return std::unique_ptr<Services>(std::make_unique<SteamServices>(std::move(library), api, interfaces));
}

} // namespace teserra::platform
