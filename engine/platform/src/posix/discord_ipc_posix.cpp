// The POSIX part of Discord's IPC (Linux): a Unix socket `discord-ipc-<n>` in the runtime directory, or in
// the directories of Discord's Flatpak and Snap packages, read without waiting.

#include "common/discord_ipc.hpp"
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <system_error>

namespace teserra::platform::discord {

namespace {

// The directory Discord puts its sockets in: the first of these variables that is set, else /tmp.
[[nodiscard]] std::string runtimeDirectory() {
    for (const char* name : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
        const char* value = std::getenv(name); // NOLINT(concurrency-mt-unsafe): the engine never sets these
        if (value != nullptr && *value != '\0') {
            return value;
        }
    }
    return "/tmp";
}

class SocketConnection final : public Connection {
public:
    explicit SocketConnection(int socket) noexcept
        : m_socket(socket) {}
    ~SocketConnection() override { close(m_socket); }
    SocketConnection(const SocketConnection&) = delete;
    SocketConnection& operator=(const SocketConnection&) = delete;
    SocketConnection(SocketConnection&&) = delete;
    SocketConnection& operator=(SocketConnection&&) = delete;

    Result<void> write(std::span<const std::byte> bytes) override {
        while (!bytes.empty()) {
            // MSG_NOSIGNAL: a client that went away is an error, not a SIGPIPE that ends the game.
            const ssize_t sent = send(m_socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
            if (sent < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return fail(ErrorCode::IoFailure, Module::Platform, "Cannot write to Discord: {}",
                            std::generic_category().message(errno));
            }
            bytes = bytes.subspan(static_cast<usize>(sent));
        }
        return {};
    }

    Result<usize> read(std::span<std::byte> bytes) override {
        const ssize_t received = recv(m_socket, bytes.data(), bytes.size(), MSG_DONTWAIT);
        if (received > 0) {
            return static_cast<usize>(received);
        }
        if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            return usize{0};
        }
        return fail(ErrorCode::IoFailure, Module::Platform, "Discord closed the connection");
    }

private:
    int m_socket = -1;
};

} // namespace

Result<std::unique_ptr<Connection>> connectToDiscord() {
    const std::string base = runtimeDirectory();
    for (const std::string_view package : {"", "app/com.discordapp.Discord/", "snap.discord/"}) {
        for (int index = 0; index < 10; ++index) {
            const std::string path = std::format("{}/{}discord-ipc-{}", base, package, index);
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            if (path.size() >= sizeof(address.sun_path)) {
                continue;
            }
            std::memcpy(static_cast<char*>(address.sun_path), path.c_str(), path.size() + 1);
            const int handle = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (handle < 0) {
                return fail(ErrorCode::IoFailure, Module::Platform, "Cannot make a socket for Discord: {}",
                            std::generic_category().message(errno));
            }
            if (connect(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
                return std::unique_ptr<Connection>(std::make_unique<SocketConnection>(handle));
            }
            close(handle);
        }
    }
    return fail(ErrorCode::NotFound, Module::Platform, "Discord is not running (no socket in '{}')", base);
}

u32 currentProcessId() noexcept {
    return static_cast<u32>(getpid());
}

} // namespace teserra::platform::discord
