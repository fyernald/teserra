#pragma once

// Steam as a platform service (ADR-0046, docs/architecture/platform-abstraction.md#steam): the Steam API
// library is loaded at run time and called through its flat C interface, so no build needs the Steamworks
// SDK and one executable runs with Steam and without it.
//
//     NativeFileSystem fileSystem;
//     const std::string library = *fileSystem.executableDirectory() + "/" +
//     std::string(steamLibraryFileName()); if (Result<std::unique_ptr<Services>> steam =
//     openSteamServices({.libraryPath = library, .appId = 480})) {
//         services.add(std::move(*steam));
//     }

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/services.hpp>

#include <memory>
#include <string>
#include <string_view>

namespace teserra::platform {

/// How to reach Steam.
struct SteamServicesDesc {
    /// The Steam API library to load, as an absolute UTF-8 path: the one that the game ships next to its
    /// executable, copied from the Steamworks SDK (steamLibraryFileName()).
    std::string libraryPath{};
    /// The game's Steam app id, for a development build started outside Steam: it is set as the process's
    /// `SteamAppId` before Steam starts, in place of a steam_appid.txt. 0 leaves it to the Steam client that
    /// started the game, as an exported build does.
    u32 appId = 0;
};

/// The file name of the Steam API library on this OS: "steam_api64.dll" on Windows, "libsteam_api.so" on
/// Linux.
[[nodiscard]] std::string_view steamLibraryFileName() noexcept;

/// Loads the Steam API library and starts Steam. The service unlocks achievements, sets stats, shows the
/// presence's lines as Steam's rich presence `status`, reports the overlay and tells a Steam Deck; writes
/// made before Steam has sent the player's stats wait until it has. It shuts Steam down and unloads the
/// library when destroyed, and must be destroyed on the thread that opened it.
///
/// Errors: NotFound (no library at the path), Unsupported (the library lacks a function the engine calls,
/// a much older or newer SDK), DeviceFailure (Steam did not start: the client is not running, the player
/// does not own the app or the versions do not match; the message has Steam's reason), and the errors of
/// DynamicLibrary::open(). A game logs the error and goes on without Steam.
[[nodiscard]] Result<std::unique_ptr<Services>> openSteamServices(const SteamServicesDesc& desc);

} // namespace teserra::platform
