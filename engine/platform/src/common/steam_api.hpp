#pragma once

// The part of the Steam API's flat C interface that the engine calls (ADR-0046), loaded from the library at
// run time: the one table of names and signatures, written after steam_api_flat.h of the Steamworks SDK. An
// interface's accessor carries its version in its name; the newest one listed is tried first, so libraries of
// a few SDK releases work. No Steamworks header is included: the types here are the C types the SDK's
// typedefs stand for.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/dynamic_library.hpp>

#include <array>
#include <span>
#include <string_view>

namespace teserra::platform::steam {

static_assert(sizeof(void*) == 8, "The Steam API's callback layout below is the one of 64-bit builds");

/// HSteamPipe and HSteamUser.
using Handle = i32;

/// CallbackMsg_t: one callback that manual dispatch hands over. The SDK packs it to 8 bytes on Windows and 4
/// on Linux; with these members both give this 64-bit layout.
struct CallbackMessage {
    Handle user = 0;
    i32 id = 0;         ///< k_iCallback of the callback's struct.
    u8* data = nullptr; ///< The callback's struct.
    i32 size = 0;       ///< Its size in bytes.
};
static_assert(sizeof(CallbackMessage) == 24);

/// The callbacks the engine reads (k_iCallback of their structs).
inline constexpr i32 kGameOverlayActivated = 331; ///< GameOverlayActivated_t: u8 m_bActive first.
inline constexpr i32 kUserStatsReceived = 1101;   ///< UserStatsReceived_t: EResult at byte 8.

/// EFloatingGamepadTextInputMode: one line, or several.
inline constexpr i32 kTextInputSingleLine = 0;
inline constexpr i32 kTextInputMultipleLines = 1;

/// InputHandle_t: one controller of Steam Input.
using InputHandle = u64;
/// STEAM_INPUT_MAX_COUNT: the most controllers ISteamInput::GetConnectedControllers() writes.
inline constexpr usize kMaxControllers = 16;
/// ESteamInputGlyphSize: k_ESteamInputGlyphSize_Medium.
inline constexpr i32 kGlyphMedium = 1;

/// EXboxOrigin: the inputs of an Xbox controller, which Steam Input turns into the origin of the same input
/// on the controller in the player's hands.
enum class XboxOrigin : u8 {
    A = 0,
    B = 1,
    X = 2,
    Y = 3,
    LeftBumper = 4,
    RightBumper = 5,
    Menu = 6,
    View = 7,
    LeftTriggerPull = 8,
    RightTriggerPull = 10,
    LeftStickClick = 13,
    LeftStickNorth = 14,
    LeftStickSouth = 15,
    LeftStickWest = 16,
    LeftStickEast = 17,
    RightStickClick = 19,
    RightStickNorth = 20,
    RightStickSouth = 21,
    RightStickWest = 22,
    RightStickEast = 23,
    DpadNorth = 24,
    DpadSouth = 25,
    DpadWest = 26,
    DpadEast = 27,
};

/// ESteamAPIInitResult: k_ESteamAPIInitResult_OK.
inline constexpr i32 kInitOk = 0;
/// EResult: k_EResultOK.
inline constexpr i32 kResultOk = 1;
/// The size of SteamErrMsg, the text that SteamAPI_InitFlat writes its reason into.
inline constexpr usize kErrorMessageSize = 1024;

/// The functions, resolved from one library. Members marked optional are null when the library lacks them.
struct Api {
    i32 (*initFlat)(char* errorMessage) = nullptr;   ///< SteamAPI_InitFlat; returns ESteamAPIInitResult.
    void (*shutdown)() = nullptr;                    ///< SteamAPI_Shutdown.
    Handle (*pipe)() = nullptr;                      ///< SteamAPI_GetHSteamPipe.
    void (*dispatchInit)() = nullptr;                ///< SteamAPI_ManualDispatch_Init.
    void (*dispatchRunFrame)(Handle pipe) = nullptr; ///< ..._RunFrame.
    bool (*dispatchNext)(Handle pipe, CallbackMessage* message) = nullptr; ///< ..._GetNextCallback.
    void (*dispatchFree)(Handle pipe) = nullptr;                           ///< ..._FreeLastCallback.

    void* (*userStats)() = nullptr; ///< SteamAPI_SteamUserStats_vNNN.
    void* (*friends)() = nullptr;   ///< SteamAPI_SteamFriends_vNNN.
    void* (*user)() = nullptr;      ///< SteamAPI_SteamUser_vNNN.
    void* (*utils)() = nullptr;     ///< SteamAPI_SteamUtils_vNNN.

    bool (*requestCurrentStats)(void* stats) = nullptr; ///< Optional: newer SDKs load stats themselves.
    bool (*setAchievement)(void* stats, const char* id) = nullptr;
    bool (*clearAchievement)(void* stats, const char* id) = nullptr;
    bool (*getAchievement)(void* stats, const char* id, bool* achieved) = nullptr;
    bool (*setStatInt32)(void* stats, const char* id, i32 value) = nullptr;
    bool (*setStatFloat)(void* stats, const char* id, f32 value) = nullptr;
    bool (*getStatInt32)(void* stats, const char* id, i32* value) = nullptr;
    bool (*getStatFloat)(void* stats, const char* id, f32* value) = nullptr;
    bool (*storeStats)(void* stats) = nullptr;

    const char* (*personaName)(void* friends) = nullptr;
    bool (*setRichPresence)(void* friends, const char* key, const char* value) = nullptr;
    void (*clearRichPresence)(void* friends) = nullptr;
    u64 (*steamId)(void* user) = nullptr;
    bool (*runningOnSteamDeck)(void* utils) = nullptr; ///< Optional: older libraries lack it.
    /// Optional: ShowFloatingGamepadTextInput, with an EFloatingGamepadTextInputMode and the field's rect.
    bool (*showFloatingTextInput)(void* utils, i32 mode, i32 x, i32 y, i32 width, i32 height) = nullptr;

    /// Steam Input, for glyphs: optional, all of it or none (`input` is null then).
    void* (*input)() = nullptr;                                               ///< SteamAPI_SteamInput_vNNN.
    bool (*inputInit)(void* input, bool explicitlyCallRunFrame) = nullptr;    ///< ISteamInput::Init.
    void (*inputShutdown)(void* input) = nullptr;                             ///< ISteamInput::Shutdown.
    void (*inputRunFrame)(void* input, bool reserved) = nullptr;              ///< ISteamInput::RunFrame.
    i32 (*connectedControllers)(void* input, InputHandle* handles) = nullptr; ///< kMaxControllers of them.
    /// GetActionOriginFromXboxOrigin: an EXboxOrigin as the EInputActionOrigin of the controller.
    i32 (*originFromXbox)(void* input, InputHandle controller, i32 xboxOrigin) = nullptr;
    /// GetGlyphPNGForActionOrigin: the path of a PNG of an origin, of an ESteamInputGlyphSize.
    const char* (*glyphPng)(void* input, i32 origin, i32 size, u32 flags) = nullptr;
};

/// The accessor names to try for each interface, newest first.
inline constexpr std::array<std::string_view, 2> kUserStatsAccessors{"SteamAPI_SteamUserStats_v013",
                                                                     "SteamAPI_SteamUserStats_v012"};
inline constexpr std::array<std::string_view, 2> kFriendsAccessors{"SteamAPI_SteamFriends_v018",
                                                                   "SteamAPI_SteamFriends_v017"};
inline constexpr std::array<std::string_view, 3> kUserAccessors{
    "SteamAPI_SteamUser_v023", "SteamAPI_SteamUser_v022", "SteamAPI_SteamUser_v021"};
inline constexpr std::array<std::string_view, 2> kUtilsAccessors{"SteamAPI_SteamUtils_v010",
                                                                 "SteamAPI_SteamUtils_v009"};
/// GetGlyphPNGForActionOrigin came with SteamInput006.
inline constexpr std::array<std::string_view, 1> kInputAccessors{"SteamAPI_SteamInput_v006"};

/// Resolves every function of Api from `library`. Unsupported, naming the first function the library lacks,
/// when a required one is missing.
[[nodiscard]] Result<Api> loadApi(const DynamicLibrary& library);

} // namespace teserra::platform::steam
