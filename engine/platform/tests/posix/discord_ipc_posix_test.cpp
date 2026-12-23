// Discord's IPC on Linux: the engine finds the socket `discord-ipc-<n>` in the runtime directory, writes to
// it and reads from it without waiting, and reports Discord as not running when there is none. The test plays
// Discord with a socket of its own in a temporary directory.

#include "common/discord_ipc.hpp"
#include <catch2/catch_test_macros.hpp>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

using namespace teserra;
using namespace teserra::platform;
using namespace teserra::platform::discord;

namespace {

// A temporary runtime directory, set as XDG_RUNTIME_DIR for the length of a test.
class RuntimeDirectory {
public:
    RuntimeDirectory()
        : m_path(std::filesystem::temp_directory_path() / ("teserra_discord_" + std::to_string(getpid()))) {
        std::filesystem::create_directories(m_path);
        if (const char* old = std::getenv("XDG_RUNTIME_DIR")) { // NOLINT(concurrency-mt-unsafe): one thread
            m_old = old;
        }
        setenv("XDG_RUNTIME_DIR", m_path.c_str(), 1); // NOLINT(concurrency-mt-unsafe): one thread
    }
    ~RuntimeDirectory() {
        if (m_old) {
            setenv("XDG_RUNTIME_DIR", m_old->c_str(), 1); // NOLINT(concurrency-mt-unsafe): one thread
        } else {
            unsetenv("XDG_RUNTIME_DIR"); // NOLINT(concurrency-mt-unsafe): one thread
        }
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }
    RuntimeDirectory(const RuntimeDirectory&) = delete;
    RuntimeDirectory& operator=(const RuntimeDirectory&) = delete;
    RuntimeDirectory(RuntimeDirectory&&) = delete;
    RuntimeDirectory& operator=(RuntimeDirectory&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    std::filesystem::path m_path;
    std::optional<std::string> m_old;
};

// A listening socket at `path`, as Discord makes one.
int listenAt(const std::filesystem::path& path) {
    const int server = socket(AF_UNIX, SOCK_STREAM, 0);
    REQUIRE(server >= 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::string text = path.string();
    REQUIRE(text.size() < sizeof(address.sun_path));
    std::memcpy(static_cast<char*>(address.sun_path), text.c_str(), text.size() + 1);
    REQUIRE(bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    REQUIRE(listen(server, 1) == 0);
    return server;
}

} // namespace

TEST_CASE("Discord IPC on Linux: no socket means Discord is not running", "[platform][services][discord]") {
    const RuntimeDirectory directory;
    const Result<std::unique_ptr<Connection>> connection = connectToDiscord();
    REQUIRE_FALSE(connection.has_value());
    CHECK(connection.error().code == ErrorCode::NotFound);
}

TEST_CASE("Discord IPC on Linux: talks to the socket in the runtime directory",
          "[platform][services][discord]") {
    const RuntimeDirectory directory;
    const int server = listenAt(directory.path() / "discord-ipc-0");

    Result<std::unique_ptr<Connection>> connection = connectToDiscord();
    REQUIRE(connection.has_value());
    const int client = accept(server, nullptr, nullptr);
    REQUIRE(client >= 0);

    std::array<std::byte, 64> buffer{};
    CHECK((*connection)->read(buffer) == usize{0}); // nothing yet, and no waiting

    const std::vector<std::byte> handshake = encodeFrame(Opcode::Handshake, handshakeJson("1234"));
    REQUIRE((*connection)->write(handshake).has_value());
    std::vector<std::byte> received(handshake.size());
    CHECK(recv(client, received.data(), received.size(), MSG_WAITALL) ==
          static_cast<ssize_t>(handshake.size()));
    CHECK(received == handshake);

    const std::vector<std::byte> ready = encodeFrame(Opcode::Frame, R"({"evt":"READY"})");
    REQUIRE(send(client, ready.data(), ready.size(), 0) == static_cast<ssize_t>(ready.size()));
    usize read = 0;
    for (int attempt = 0; attempt < 100 && read == 0; ++attempt) {
        const Result<usize> got = (*connection)->read(buffer);
        REQUIRE(got.has_value());
        read = *got;
        if (read == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
    }
    CHECK(read == ready.size());

    close(client);
    CHECK_FALSE((*connection)->read(buffer).has_value()); // Discord went away
    close(server);
    CHECK(currentProcessId() == static_cast<u32>(getpid()));
}
