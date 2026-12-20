#pragma once

// Discord's local IPC for rich presence (#609, ADR-0046): frames of a little-endian opcode and length and a
// JSON body, over a named pipe on Windows and a Unix socket on Linux. The protocol is portable and tested
// with a fake connection; only finding and opening the pipe or socket is per OS (src/windows, src/posix).

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/clock.hpp>
#include <teserra/platform/discord_services.hpp>
#include <teserra/platform/services.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::platform::discord {

/// The kind of a frame; the frame's header keeps it as a little-endian u32.
enum class Opcode : u8 {
    Handshake = 0, ///< The first frame the game sends: the protocol version and the application id.
    Frame = 1,     ///< A command or an event, JSON.
    Close = 2,     ///< Either side ends the connection; the body says why.
    Ping = 3,      ///< Answered with a Pong of the same body.
    Pong = 4,
};

/// One frame: its opcode and its JSON body.
struct Frame {
    Opcode opcode = Opcode::Frame;
    std::string json{};

    friend bool operator==(const Frame&, const Frame&) = default;
};

/// The largest body the engine reads; Discord's are far smaller, so a larger one means a broken stream.
inline constexpr u32 kMaxFrameBytes = 64 * 1024;

/// The bytes of a frame of `opcode` with the body `json`.
[[nodiscard]] std::vector<std::byte> encodeFrame(Opcode opcode, std::string_view json);

/// Takes the first complete frame off the front of `buffer`: nothing while it is incomplete, InvalidData
/// when the stream cannot be a Discord stream (an unknown opcode or a body over kMaxFrameBytes).
[[nodiscard]] Result<std::optional<Frame>> takeFrame(std::vector<std::byte>& buffer);

/// `text` as the inside of a JSON string: quotes, backslashes and control characters escaped.
[[nodiscard]] std::string escapeJson(std::string_view text);

/// The handshake's body for the Discord application `applicationId`.
[[nodiscard]] std::string handshakeJson(std::string_view applicationId);

/// The body of a SET_ACTIVITY command for process `processId` that shows `presence`, or clears the activity
/// when it is null. Empty strings and a party without a size are left out; times go as milliseconds.
[[nodiscard]] std::string activityJson(const Presence* presence, u32 processId, u64 nonce);

/// Whether a Frame's body is Discord's READY event (its "evt"), which answers a handshake it accepted.
[[nodiscard]] bool isReady(std::string_view json) noexcept;

/// A byte stream to the Discord client.
class Connection {
public:
    virtual ~Connection() = default;
    /// Writes all of `bytes`. IoFailure when the client went away.
    [[nodiscard]] virtual Result<void> write(std::span<const std::byte> bytes) = 0;
    /// Reads what has arrived into `bytes` without waiting: 0 when nothing has. IoFailure when the client
    /// went away.
    [[nodiscard]] virtual Result<usize> read(std::span<std::byte> bytes) = 0;

protected:
    Connection() = default;
    Connection(const Connection&) = default;
    Connection& operator=(const Connection&) = default;
    Connection(Connection&&) = default;
    Connection& operator=(Connection&&) = default;
};

/// Opens a connection to the Discord client: what connectToDiscord() does, or a fake in tests.
using Connector = std::function<Result<std::unique_ptr<Connection>>()>;

/// Opens the first of Discord's pipes or sockets `discord-ipc-0` to `discord-ipc-9` that a client listens
/// on. NotFound when none does (Discord is not running). Per OS.
[[nodiscard]] Result<std::unique_ptr<Connection>> connectToDiscord();

/// This process's id, which SET_ACTIVITY names. Per OS.
[[nodiscard]] u32 currentProcessId() noexcept;

/// makeDiscordServices() with the connections that `connect` opens, for tests.
[[nodiscard]] std::unique_ptr<Services> makeServices(DiscordServicesDesc desc, const Clock& clock,
                                                     Connector connect);

} // namespace teserra::platform::discord
