// Crash capture on Linux (#554): a text report with the signal and a backtrace.
//
// The handler runs on an alternate stack, so a stack overflow still has one, and calls only async-signal-safe
// functions (open, write, clock_gettime, backtrace_symbols_fd); backtrace() is safe once it has run before,
// which install does. Then the default action ends the process, so its exit status still says how it died.

#include <teserra/platform/crash_handler.hpp>

#include "../common/crash_report.hpp"
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <span>
#include <string_view>

namespace teserra::platform {

namespace {

constexpr std::array kCrashSignals{SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};

// Everything the handler uses is set at install, so a crash needs no allocation.
struct CrashState {
    std::array<char, 4096> directory{}; // with the trailing separator
    usize directoryLength = 0;
    std::atomic_flag crashing;
};

CrashState crashState;

// The alternate signal stack of the thread that installed the handler.
alignas(16) std::array<std::byte, std::size_t{64} * 1024> signalStack;

void writeAll(int fd, std::string_view text) noexcept {
    while (!text.empty()) {
        const ssize_t written = ::write(fd, text.data(), text.size());
        if (written <= 0) {
            if (written < 0 && errno == EINTR) {
                continue;
            }
            return;
        }
        text.remove_prefix(static_cast<usize>(written));
    }
}

// `value` in decimal or in hexadecimal with 0x, without allocating.
std::string_view formatNumber(std::span<char, 24> out, u64 value, bool hexadecimal) noexcept {
    const u64 base = hexadecimal ? 16 : 10;
    usize start = out.size();
    do {
        out[--start] = "0123456789abcdef"[value % base];
        value /= base;
    } while (value != 0);
    if (hexadecimal) {
        out[--start] = 'x';
        out[--start] = '0';
    }
    return {out.data() + start, out.size() - start};
}

std::string_view signalName(int signalNumber) noexcept {
    switch (signalNumber) {
        case SIGSEGV:
            return "SIGSEGV (invalid memory access)";
        case SIGBUS:
            return "SIGBUS (bus error)";
        case SIGFPE:
            return "SIGFPE (arithmetic fault)";
        case SIGILL:
            return "SIGILL (illegal instruction)";
        case SIGABRT:
            return "SIGABRT (abort)";
        default:
            return "unknown signal";
    }
}

void writeReport(int fd, int signalNumber, const siginfo_t* info) noexcept {
    std::array<char, 24> number{};
    writeAll(fd, "Teserra crash report\nSignal: ");
    writeAll(fd, formatNumber(number, static_cast<u64>(signalNumber), false));
    writeAll(fd, " ");
    writeAll(fd, signalName(signalNumber));
    if (signalNumber != SIGABRT) {
        writeAll(fd, "\nAddress: ");
        writeAll(fd, formatNumber(number, reinterpret_cast<std::uintptr_t>(info->si_addr), true));
    }
    writeAll(fd, "\nProcess: ");
    writeAll(fd, formatNumber(number, static_cast<u64>(::getpid()), false));
    writeAll(fd, "\nBacktrace (addr2line -e <binary> resolves the offsets):\n");
    std::array<void*, 64> frames{};
    const int count = ::backtrace(frames.data(), static_cast<int>(frames.size()));
    ::backtrace_symbols_fd(frames.data(), count, fd);
}

void onCrash(int signalNumber, siginfo_t* info, void* /*context*/) {
    // SA_RESETHAND has restored the default action, so a crash in here ends the process.
    if (crashState.crashing.test_and_set()) {
        for (;;) {
            ::pause(); // another thread is reporting, and the process ends after it
        }
    }

    timespec now{};
    ::clock_gettime(CLOCK_REALTIME, &now);
    std::array<char, 64> name{};
    const usize nameLength = detail::crashReportName(name, now.tv_sec, static_cast<u32>(::getpid()), "txt");
    std::array<char, 4200> path{};
    if (nameLength == 0 || crashState.directoryLength + nameLength >= path.size()) {
        writeAll(STDERR_FILENO, "Crash report not written: the path is too long\n");
    } else {
        usize length = 0;
        for (; length < crashState.directoryLength; ++length) {
            path[length] = crashState.directory[length];
        }
        for (usize i = 0; i <= nameLength; ++i) { // with the terminator
            path[length + i] = name[i];
        }
        length += nameLength;

        const int fd = ::open(path.data(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd < 0) {
            writeAll(STDERR_FILENO, "Crash report not written: the file cannot be created\n");
        } else {
            writeReport(fd, signalNumber, info);
            const bool hasContent = ::lseek(fd, 0, SEEK_END) > 0;
            ::close(fd);
            if (hasContent) {
                writeAll(STDERR_FILENO, "Crash report: ");
                writeAll(STDERR_FILENO, {path.data(), length});
                writeAll(STDERR_FILENO, "\n");
            }
        }
    }

    // A fault happens again when the handler returns, now with the default action; a raised signal (abort,
    // kill) does not, so it is raised again. Blocked in the handler, it arrives when the handler returns.
    if (info->si_code <= 0) {
        ::raise(signalNumber);
    }
}

} // namespace

Result<void> installCrashHandler(const CrashHandlerDesc& desc) {
    TESERRA_TRY_ASSIGN(const std::filesystem::path directory, detail::prepareCrashDirectory(desc.directory));
    const std::string& native = directory.native();
    const bool hasSeparator = !native.empty() && native.back() == '/';
    const usize length = native.size() + (hasSeparator ? 0 : 1);
    if (length >= crashState.directory.size()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform,
                    "The crash report directory '{}' is too long", native);
    }
    native.copy(crashState.directory.data(), native.size());
    if (!hasSeparator) {
        crashState.directory[native.size()] = '/';
    }
    crashState.directoryLength = length;

    // The first backtrace() loads the unwinder, which allocates; do it now rather than in the handler.
    std::array<void*, 1> frame{};
    ::backtrace(frame.data(), static_cast<int>(frame.size()));

    stack_t stack{};
    stack.ss_sp = signalStack.data();
    stack.ss_size = signalStack.size();
    ::sigaltstack(&stack, nullptr);

    struct sigaction action{};
    action.sa_sigaction = onCrash;
    // The flags are an int, and glibc's SA_RESETHAND is the unsigned 0x80000000.
    action.sa_flags = static_cast<int>(SA_SIGINFO | SA_ONSTACK | SA_RESETHAND);
    sigemptyset(&action.sa_mask);
    for (const int signalNumber : kCrashSignals) {
        ::sigaction(signalNumber, &action, nullptr);
    }
    return {};
}

namespace detail {

u32 currentProcessId() noexcept {
    return static_cast<u32>(::getpid());
}

} // namespace detail

} // namespace teserra::platform
