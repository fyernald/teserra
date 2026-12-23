// The Windows part of Discord's IPC: the named pipe `\\.\pipe\discord-ipc-<n>`, read without waiting by
// asking first how much has arrived.

#include "common/discord_ipc.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>

#include <algorithm>
#include <format>
#include <string>

namespace teserra::platform::discord {

namespace {

class PipeConnection final : public Connection {
public:
    explicit PipeConnection(HANDLE pipe) noexcept
        : m_pipe(pipe) {}
    ~PipeConnection() override { CloseHandle(m_pipe); }
    PipeConnection(const PipeConnection&) = delete;
    PipeConnection& operator=(const PipeConnection&) = delete;
    PipeConnection(PipeConnection&&) = delete;
    PipeConnection& operator=(PipeConnection&&) = delete;

    Result<void> write(std::span<const std::byte> bytes) override {
        while (!bytes.empty()) {
            DWORD written = 0;
            const DWORD size = static_cast<DWORD>(std::min<usize>(bytes.size(), 0x10000));
            if (WriteFile(m_pipe, bytes.data(), size, &written, nullptr) == 0) {
                return fail(ErrorCode::IoFailure, Module::Platform,
                            "Cannot write to Discord: Windows error {}", GetLastError());
            }
            bytes = bytes.subspan(written);
        }
        return {};
    }

    Result<usize> read(std::span<std::byte> bytes) override {
        DWORD available = 0;
        if (PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &available, nullptr) == 0) {
            return fail(ErrorCode::IoFailure, Module::Platform, "Discord closed the connection");
        }
        if (available == 0) {
            return usize{0};
        }
        DWORD received = 0;
        const DWORD size = static_cast<DWORD>(std::min<usize>({bytes.size(), available, 0x10000}));
        if (ReadFile(m_pipe, bytes.data(), size, &received, nullptr) == 0) {
            return fail(ErrorCode::IoFailure, Module::Platform, "Cannot read from Discord: Windows error {}",
                        GetLastError());
        }
        return static_cast<usize>(received);
    }

private:
    HANDLE m_pipe = INVALID_HANDLE_VALUE;
};

} // namespace

Result<std::unique_ptr<Connection>> connectToDiscord() {
    for (int index = 0; index < 10; ++index) {
        const std::wstring name = std::format(L"\\\\.\\pipe\\discord-ipc-{}", index);
        const HANDLE pipe =
            CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            return std::unique_ptr<Connection>(std::make_unique<PipeConnection>(pipe));
        }
    }
    return fail(ErrorCode::NotFound, Module::Platform, "Discord is not running (no discord-ipc pipe)");
}

u32 currentProcessId() noexcept {
    return static_cast<u32>(GetCurrentProcessId());
}

} // namespace teserra::platform::discord
