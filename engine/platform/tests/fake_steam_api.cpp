// A stand-in for the Steam API library that steam_services_test.cpp loads: it exports the flat C functions
// the engine calls, under their Steamworks names, checks the interface pointers they get and records each
// call as text. Test-only functions (fakeSteam*) set what it answers and queue callbacks. Nothing of the C++
// library crosses the boundary: the test reads the record one string at a time. Built like the DynamicLibrary
// fixture (see CMakeLists.txt).

#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

// The engine's CallbackMessage (steam_api.hpp), under the same name: the engine calls GetNextCallback through
// a pointer that takes this type, and UndefinedBehaviorSanitizer stops a call through another type (#912).
namespace teserra::platform::steam {

struct CallbackMessage {
    std::int32_t user;
    std::int32_t id;
    std::uint8_t* data;
    std::int32_t size;
};

} // namespace teserra::platform::steam

using teserra::platform::steam::CallbackMessage;

namespace {

struct Callback {
    std::int32_t id = 0;
    std::vector<std::uint8_t> data;
};

// One object per interface, so that each function can check it got the right one.
std::array<int, 5> interfaces{};
void* const kUserStats = &interfaces[0];
void* const kFriends = &interfaces[1];
void* const kUser = &interfaces[2];
void* const kUtils = &interfaces[3];
void* const kInput = &interfaces[4];
// The one controller Steam Input sees after fakeSteamConnectController().
constexpr std::uint64_t kController = 42;
constexpr std::int32_t kPipe = 7;

struct State {
    std::int32_t initResult = 0;
    bool deck = false;
    std::vector<std::string> calls;
    std::deque<Callback> callbacks;
    Callback current;
    std::map<std::string, bool> achievements;
    std::map<std::string, std::int32_t> wholeStats;
    std::map<std::string, float> floatStats;
    bool inputStarted = false;
    bool controller = false;
    std::string glyph; // what GetGlyphPNGForActionOrigin returned last
};

State& state() {
    static State instance;
    return instance;
}

void record(const std::string& call) {
    state().calls.push_back(call);
}

// The call's name, marked when it got another interface than `expected`.
std::string checked(void* self, void* expected, const char* name) {
    return self == expected ? std::string(name) : std::string(name) + " (wrong interface)";
}

} // namespace

extern "C" {

// Test controls.

void fakeSteamReset(std::int32_t initResult, bool deck) {
    state() = State{};
    state().initResult = initResult;
    state().deck = deck;
    state().achievements["ACH_WIN"] = false;
    state().wholeStats["goblins"] = 0;
    state().floatStats["distance"] = 0.0F;
}

std::int32_t fakeSteamCallCount() {
    return static_cast<std::int32_t>(state().calls.size());
}

const char* fakeSteamCall(std::int32_t index) {
    return state().calls.at(static_cast<std::size_t>(index)).c_str();
}

void fakeSteamConnectController(bool connected) {
    state().controller = connected;
}

void fakeSteamQueueCallback(std::int32_t id, const std::uint8_t* data, std::int32_t size) {
    state().callbacks.push_back(Callback{.id = id, .data = std::vector<std::uint8_t>(data, data + size)});
}

// NOLINTBEGIN(readability-identifier-naming): the names are the Steam API's own.

// Lifetime and manual dispatch.

std::int32_t SteamAPI_InitFlat(char* errorMessage) {
    record("InitFlat");
    if (state().initResult != 0) {
        constexpr char kReason[] = "Steam is not running";
        std::memcpy(errorMessage, kReason, sizeof(kReason));
    }
    return state().initResult;
}

void SteamAPI_Shutdown() {
    record("Shutdown");
}

std::int32_t SteamAPI_GetHSteamPipe() {
    return kPipe;
}

void SteamAPI_ManualDispatch_Init() {
    record("ManualDispatch_Init");
}

void SteamAPI_ManualDispatch_RunFrame(std::int32_t pipe) {
    record(pipe == kPipe ? "RunFrame" : "RunFrame (wrong pipe)");
}

bool SteamAPI_ManualDispatch_GetNextCallback(std::int32_t pipe, CallbackMessage* message) {
    if (pipe != kPipe || state().callbacks.empty()) {
        return false;
    }
    state().current = std::move(state().callbacks.front());
    state().callbacks.pop_front();
    *message = CallbackMessage{.user = 1,
                               .id = state().current.id,
                               .data = state().current.data.data(),
                               .size = static_cast<std::int32_t>(state().current.data.size())};
    return true;
}

void SteamAPI_ManualDispatch_FreeLastCallback(std::int32_t pipe) {
    record(pipe == kPipe ? "FreeLastCallback" : "FreeLastCallback (wrong pipe)");
}

// Accessors: the newest user stats version is missing, so the engine must fall back to v012.

void* SteamAPI_SteamUserStats_v012() {
    return kUserStats;
}

void* SteamAPI_SteamFriends_v018() {
    return kFriends;
}

void* SteamAPI_SteamUser_v023() {
    return kUser;
}

void* SteamAPI_SteamUtils_v010() {
    return kUtils;
}

// ISteamUserStats.

bool SteamAPI_ISteamUserStats_RequestCurrentStats(void* self) {
    record(checked(self, kUserStats, "RequestCurrentStats"));
    return true;
}

bool SteamAPI_ISteamUserStats_SetAchievement(void* self, const char* id) {
    record(checked(self, kUserStats, "SetAchievement") + " " + id);
    const auto found = state().achievements.find(id);
    if (found == state().achievements.end()) {
        return false;
    }
    found->second = true;
    return true;
}

bool SteamAPI_ISteamUserStats_ClearAchievement(void* self, const char* id) {
    record(checked(self, kUserStats, "ClearAchievement") + " " + id);
    const auto found = state().achievements.find(id);
    if (found == state().achievements.end()) {
        return false;
    }
    found->second = false;
    return true;
}

bool SteamAPI_ISteamUserStats_GetAchievement(void* self, const char* id, bool* achieved) {
    const auto found = state().achievements.find(id);
    if (self != kUserStats || found == state().achievements.end()) {
        return false;
    }
    *achieved = found->second;
    return true;
}

bool SteamAPI_ISteamUserStats_SetStatInt32(void* self, const char* id, std::int32_t value) {
    record(checked(self, kUserStats, "SetStatInt32") + " " + id + " " + std::to_string(value));
    const auto found = state().wholeStats.find(id);
    if (found == state().wholeStats.end()) {
        return false;
    }
    found->second = value;
    return true;
}

bool SteamAPI_ISteamUserStats_SetStatFloat(void* self, const char* id, float value) {
    record(checked(self, kUserStats, "SetStatFloat") + " " + id + " " + std::to_string(value));
    const auto found = state().floatStats.find(id);
    if (found == state().floatStats.end()) {
        return false;
    }
    found->second = value;
    return true;
}

bool SteamAPI_ISteamUserStats_GetStatInt32(void* self, const char* id, std::int32_t* value) {
    const auto found = state().wholeStats.find(id);
    if (self != kUserStats || found == state().wholeStats.end()) {
        return false;
    }
    *value = found->second;
    return true;
}

bool SteamAPI_ISteamUserStats_GetStatFloat(void* self, const char* id, float* value) {
    const auto found = state().floatStats.find(id);
    if (self != kUserStats || found == state().floatStats.end()) {
        return false;
    }
    *value = found->second;
    return true;
}

bool SteamAPI_ISteamUserStats_StoreStats(void* self) {
    record(checked(self, kUserStats, "StoreStats"));
    return true;
}

// ISteamFriends, ISteamUser, ISteamUtils.

const char* SteamAPI_ISteamFriends_GetPersonaName(void* self) {
    return self == kFriends ? "Ada" : "";
}

bool SteamAPI_ISteamFriends_SetRichPresence(void* self, const char* key, const char* value) {
    record(checked(self, kFriends, "SetRichPresence") + " " + key + "=" + value);
    return true;
}

void SteamAPI_ISteamFriends_ClearRichPresence(void* self) {
    record(checked(self, kFriends, "ClearRichPresence"));
}

std::uint64_t SteamAPI_ISteamUser_GetSteamID(void* self) {
    return self == kUser ? 76561197960287930ULL : 0;
}

bool SteamAPI_ISteamUtils_IsSteamRunningOnSteamDeck(void* self) {
    return self == kUtils && state().deck;
}

bool SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput(void* self, std::int32_t mode, std::int32_t x,
                                                       std::int32_t y, std::int32_t width,
                                                       std::int32_t height) {
    record(checked(self, kUtils, "ShowFloatingGamepadTextInput") + " " + std::to_string(mode) + " " +
           std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(width) + " " +
           std::to_string(height));
    return state().deck;
}

// ISteamInput: an origin is the Xbox origin plus 100, and its glyph is "/glyphs/<origin>.png". Only a
// started Steam Input that has run a frame sees the controller.

void* SteamAPI_SteamInput_v006() {
    return kInput;
}

bool SteamAPI_ISteamInput_Init(void* self, bool explicitlyCallRunFrame) {
    state().inputStarted = self == kInput && explicitlyCallRunFrame;
    return state().inputStarted;
}

bool SteamAPI_ISteamInput_Shutdown(void* self) {
    state().inputStarted = state().inputStarted && self != kInput;
    return true;
}

void SteamAPI_ISteamInput_RunFrame(void* /*self*/, bool /*reserved*/) {
}

std::int32_t SteamAPI_ISteamInput_GetConnectedControllers(void* self, std::uint64_t* handles) {
    if (self != kInput || !state().inputStarted || !state().controller) {
        return 0;
    }
    handles[0] = kController;
    return 1;
}

std::int32_t SteamAPI_ISteamInput_GetActionOriginFromXboxOrigin(void* self, std::uint64_t controller,
                                                                std::int32_t xboxOrigin) {
    return self == kInput && controller == kController ? xboxOrigin + 100 : 0;
}

const char* SteamAPI_ISteamInput_GetGlyphPNGForActionOrigin(void* self, std::int32_t origin,
                                                            std::int32_t size, std::uint32_t flags) {
    if (self != kInput || origin == 0 || size != 1 || flags != 0) {
        return nullptr;
    }
    state().glyph = "/glyphs/" + std::to_string(origin) + ".png";
    return state().glyph.c_str();
}

// NOLINTEND(readability-identifier-naming)

} // extern "C"
