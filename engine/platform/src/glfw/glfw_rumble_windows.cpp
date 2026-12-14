// Gamepad motors on Windows through XInput, which drives the motors of Xbox-style controllers. XInput is
// loaded at run time (xinput1_4.dll, else xinput9_1_0.dll), so the engine runs without it.
//
// GLFW names its joysticks by slot and XInput its controllers by user index, and GLFW does not say which is
// which. GLFW gives the XInput controllers its slots in the order it finds them, so the n-th XInput joystick
// (those whose GUID starts with "xinput") is taken to be the n-th connected XInput user index.

#include "glfw/glfw_rumble.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <GLFW/glfw3.h>
#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <cstring>
#include <optional>

namespace teserra::platform {

namespace {

using GetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using SetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);

struct XInputApi {
    GetStateFunction getState = nullptr;
    SetStateFunction setState = nullptr;
};

const XInputApi& xinput() {
    static const XInputApi kApi = [] {
        XInputApi loaded;
        HMODULE module = LoadLibraryW(L"xinput1_4.dll");
        if (module == nullptr) {
            module = LoadLibraryW(L"xinput9_1_0.dll");
        }
        if (module != nullptr) {
            // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast): GetProcAddress returns a bare pointer
            loaded.getState = reinterpret_cast<GetStateFunction>(GetProcAddress(module, "XInputGetState"));
            loaded.setState = reinterpret_cast<SetStateFunction>(GetProcAddress(module, "XInputSetState"));
            // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
        }
        return loaded;
    }();
    return kApi;
}

bool isXInputJoystick(int jid) {
    const char* guid = glfwGetJoystickGUID(jid);
    // GLFW's GUID of an XInput controller: "xinput" in hex, then the device subtype.
    return guid != nullptr && std::strncmp(guid, "78696e707574", 12) == 0;
}

// The XInput user index of the GLFW joystick `jid`, by order (see the top of the file).
std::optional<DWORD> userIndexOf(int jid) {
    const XInputApi& api = xinput();
    if (api.getState == nullptr || api.setState == nullptr || !isXInputJoystick(jid)) {
        return std::nullopt;
    }
    int rank = 0;
    for (int other = GLFW_JOYSTICK_1; other < jid; ++other) {
        if (glfwJoystickPresent(other) == GLFW_TRUE && isXInputJoystick(other)) {
            ++rank;
        }
    }
    for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
        XINPUT_STATE state{};
        if (api.getState(index, &state) != ERROR_SUCCESS) {
            continue;
        }
        if (rank == 0) {
            return index;
        }
        --rank;
    }
    return std::nullopt;
}

WORD motor(f32 strength) {
    return static_cast<WORD>(std::clamp(strength, 0.0F, 1.0F) * 65535.0F);
}

} // namespace

bool canDriveMotors(int jid) {
    return userIndexOf(jid).has_value();
}

bool setMotors(int jid, f32 low, f32 high) {
    const std::optional<DWORD> index = userIndexOf(jid);
    if (!index) {
        return false;
    }
    XINPUT_VIBRATION vibration{.wLeftMotorSpeed = motor(low), .wRightMotorSpeed = motor(high)};
    return xinput().setState(*index, &vibration) == ERROR_SUCCESS;
}

} // namespace teserra::platform
