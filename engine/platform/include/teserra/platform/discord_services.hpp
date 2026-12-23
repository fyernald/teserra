#pragma once

// Discord as a platform service (#609, ADR-0046, docs/architecture/platform-abstraction.md#discord): rich
// presence over Discord's local IPC, written in the engine, so there is no Discord library to ship. Only the
// presence part of Services does anything; the rest are no-ops.
//
//     services.add(makeDiscordServices({.applicationId = "123456789012345678"}, platform.clock()));
//     services.setPresence({.state = "Level 3", .details = "12 goblins left", .largeImage = "logo"});

#include <teserra/platform/clock.hpp>
#include <teserra/platform/services.hpp>

#include <chrono>
#include <memory>
#include <string>

namespace teserra::platform {

/// How to reach Discord.
struct DiscordServicesDesc {
    /// The game's application id from Discord's developer portal, where its image keys are uploaded too.
    std::string applicationId{};
    /// How long to wait before looking for Discord again while it is not running or after it went away.
    std::chrono::nanoseconds retryInterval = std::chrono::seconds{5};
};

/// The least time between two presences sent to Discord, which takes five every twenty seconds; a presence
/// set sooner waits and only the newest is sent.
inline constexpr std::chrono::nanoseconds kDiscordPresenceInterval = std::chrono::seconds{4};

/// Discord as a service named "discord". It never fails: while Discord is not running it is Offline and
/// looks for it again every `retryInterval` in update(), without waiting; once Discord answers it is
/// Connected (a ServiceStatusChanged reports each change) and sends the newest presence. `clock` must outlive
/// the service. Not thread-safe; reads and writes never block for long.
[[nodiscard]] std::unique_ptr<Services> makeDiscordServices(DiscordServicesDesc desc, const Clock& clock);

} // namespace teserra::platform
