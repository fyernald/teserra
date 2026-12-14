// Crash capture on Windows (#554): a minidump of the crash, written by a thread that waits for it.
//
// The unhandled exception filter runs on the crashing thread, which may have no stack left (a stack overflow)
// or hold a lock the writer would need (the heap's), so it only hands the exception to the writer thread,
// started at install, and waits. abort() does not raise an exception: its SIGABRT handler captures the
// context and takes the same path, then abort() ends the process as it would have.

#include <teserra/platform/crash_handler.hpp>

#include "../common/crash_report.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>
// After windows.h, which it needs.
#include <dbghelp.h>
#include <intrin.h>

#include <array>
#include <csignal>
#include <cstdlib>
#include <string_view>

namespace teserra::platform {

namespace {

constexpr usize kMaxDirectory = 4096;
constexpr usize kMaxPath = kMaxDirectory + 64; // the directory and a report name
using PathBuffer = std::array<wchar_t, kMaxPath>;

// Everything the handlers use is set at install, so a crash needs no allocation and no lock.
struct CrashState {
    std::array<wchar_t, kMaxDirectory> directory{}; // with the trailing separator
    usize directoryLength = 0;
    HANDLE request = nullptr; // set by the crashing thread
    HANDLE done = nullptr;    // set by the writer once the report is written (or failed)
    HANDLE writer = nullptr;
    DWORD writerId = 0;
    EXCEPTION_POINTERS* exception = nullptr;
    DWORD crashingThreadId = 0;
    LONG crashing = 0;
};

CrashState crashState;

void writeToStderr(std::string_view text) noexcept {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written,
              nullptr);
}

// Writes `value` as 0x... in hex, with no allocation.
void writeHexToStderr(u32 value) noexcept {
    std::array<char, 10> text{'0', 'x'};
    usize length = 2;
    bool started = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const u32 digit = (value >> static_cast<u32>(shift)) & 0xFU;
        started = started || digit != 0 || shift == 0;
        if (started) {
            text[length++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + (digit - 10));
        }
    }
    writeToStderr({text.data(), length});
}

// Writes the report's path into `path`, null-terminated, and returns its length, or 0 if it does not fit.
usize reportPath(PathBuffer& path) noexcept {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const u64 ticks = (static_cast<u64>(now.dwHighDateTime) << 32U) | now.dwLowDateTime; // 100 ns since 1601
    constexpr i64 kUnixEpochIn1601Seconds = 11'644'473'600;
    const i64 unixSeconds = static_cast<i64>(ticks / 10'000'000) - kUnixEpochIn1601Seconds;

    std::array<char, 64> name{};
    const usize nameLength = detail::crashReportName(name, unixSeconds, GetCurrentProcessId(), "dmp");
    if (nameLength == 0 || crashState.directoryLength + nameLength >= path.size()) {
        return 0;
    }
    usize length = 0;
    for (; length < crashState.directoryLength; ++length) {
        path[length] = crashState.directory[length];
    }
    for (usize i = 0; i < nameLength; ++i) {
        path[length++] = static_cast<wchar_t>(name[i]); // the name is ASCII
    }
    path[length] = L'\0';
    return length;
}

void announce(std::wstring_view path) noexcept {
    std::array<char, 3 * kMaxPath> utf8{}; // UTF-8 takes at most 3 bytes per UTF-16 unit
    const int length = WideCharToMultiByte(CP_UTF8, 0, path.data(), static_cast<int>(path.size()),
                                           utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr);
    writeToStderr("Crash report: ");
    writeToStderr({utf8.data(), static_cast<usize>(length > 0 ? length : 0)});
    writeToStderr("\n");
}

void writeMinidump() noexcept {
    PathBuffer path{};
    const usize length = reportPath(path);
    if (length == 0) {
        writeToStderr("Crash report not written: the path is too long\n");
        return;
    }
    const HANDLE file =
        CreateFileW(path.data(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        writeToStderr("Crash report not written: the file cannot be created\n");
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION exception{
        .ThreadId = crashState.crashingThreadId,
        .ExceptionPointers = crashState.exception,
        .ClientPointers = FALSE,
    };
    // The stacks of all threads, the memory they point to (for locals behind pointers) and thread times,
    // which stays small enough to send. Where dbghelp cannot read all that (a partial copy of memory that
    // changes or goes away under it, seen on a CI runner, #667), a smaller dump of the stacks and the modules
    // is better than no report: the file is emptied and written again.
    struct Attempt {
        int type;
        bool withException;
    };
    constexpr std::array<Attempt, 3> kAttempts{{
        {MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules, true},
        {MiniDumpNormal | MiniDumpWithThreadInfo, true},
        // Without the exception record: dbghelp answers ERROR_INVALID_USER_BUFFER (0x800706f8) for an
        // exception record it cannot read on some machines (seen on a CI runner, #667), and the dump of all
        // the threads and modules without it still shows where every thread was.
        {MiniDumpNormal | MiniDumpWithThreadInfo, false},
    }};
    bool hasContent = false;
    DWORD error = 0;
    for (const Attempt& attempt : kAttempts) {
        const BOOL written = MiniDumpWriteDump(
            GetCurrentProcess(), GetCurrentProcessId(), file, static_cast<MINIDUMP_TYPE>(attempt.type),
            attempt.withException ? &exception : nullptr, nullptr, nullptr);
        error = written != FALSE ? 0 : GetLastError();
        LARGE_INTEGER size{};
        hasContent = written != FALSE && GetFileSizeEx(file, &size) != FALSE && size.QuadPart > 0;
        if (hasContent) {
            break;
        }
        // Start the file again for the smaller dump.
        SetFilePointer(file, 0, nullptr, FILE_BEGIN);
        SetEndOfFile(file);
    }
    CloseHandle(file);
    if (!hasContent) {
        DeleteFileW(path.data());
        writeToStderr("Crash report not written: MiniDumpWriteDump failed with error ");
        writeHexToStderr(static_cast<u32>(error));
        writeToStderr("\n");
        return;
    }
    announce({path.data(), length});
}

DWORD WINAPI waitForCrash(void* /*unused*/) {
    WaitForSingleObject(crashState.request, INFINITE);
    writeMinidump();
    SetEvent(crashState.done);
    return 0;
}

// Hands the crash to the writer thread and returns once the report is written.
void reportCrash(EXCEPTION_POINTERS* exception) noexcept {
    if (GetCurrentThreadId() == crashState.writerId) {
        return; // the writer itself crashed: no report, the process ends
    }
    if (InterlockedExchange(&crashState.crashing, 1) != 0) {
        Sleep(INFINITE); // another thread is reporting, and the process ends after it
    }
    crashState.exception = exception;
    crashState.crashingThreadId = GetCurrentThreadId();
    SetEvent(crashState.request);
    const std::array<HANDLE, 2> finished{crashState.done,
                                         crashState.writer}; // the writer may be gone at exit
    WaitForMultipleObjects(static_cast<DWORD>(finished.size()), finished.data(), FALSE, INFINITE);
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* exception) {
    reportCrash(exception);
    return EXCEPTION_CONTINUE_SEARCH; // Windows ends the process as it would have
}

void onAbort(int /*signal*/) {
    CONTEXT context{};
    RtlCaptureContext(&context);
    EXCEPTION_RECORD record{};
    record.ExceptionCode = STATUS_FATAL_APP_EXIT; // what abort() reports to Windows Error Reporting
    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    record.ExceptionAddress = _ReturnAddress();
    EXCEPTION_POINTERS exception{.ExceptionRecord = &record, .ContextRecord = &context};
    reportCrash(&exception);
    // abort() continues: it ends the process without running further handlers.
}

Result<void> startWriter() {
    crashState.request = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    crashState.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (crashState.request != nullptr && crashState.done != nullptr) {
        crashState.writer = CreateThread(nullptr, 0, waitForCrash, nullptr, 0, &crashState.writerId);
    }
    if (crashState.writer == nullptr) {
        return fail(ErrorCode::Internal, Module::Platform, "Cannot start the crash report thread (error {})",
                    GetLastError());
    }
    return {};
}

} // namespace

Result<void> installCrashHandler(const CrashHandlerDesc& desc) {
    TESERRA_TRY_ASSIGN(const std::filesystem::path directory, detail::prepareCrashDirectory(desc.directory));
    const std::wstring& native = directory.native();
    const bool hasSeparator = !native.empty() && (native.back() == L'\\' || native.back() == L'/');
    const usize length = native.size() + (hasSeparator ? 0 : 1);
    if (length >= crashState.directory.size()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform,
                    "The crash report directory '{}' is too long", directory.generic_string());
    }
    if (crashState.writer == nullptr) {
        TESERRA_TRY(startWriter());
    }

    native.copy(crashState.directory.data(), native.size());
    if (!hasSeparator) {
        crashState.directory[native.size()] = L'\\';
    }
    crashState.directoryLength = length;

    // A stack overflow leaves the filter only the guard page; keep more for it on this thread.
    ULONG stackGuarantee = 32 * 1024;
    SetThreadStackGuarantee(&stackGuarantee);
    // The Debug CRT's "abort() has been called" box would wait before the report is written.
    _set_abort_behavior(0, _WRITE_ABORT_MSG);
    std::signal(SIGABRT, onAbort);
    SetUnhandledExceptionFilter(onUnhandledException);
    return {};
}

namespace detail {

u32 currentProcessId() noexcept {
    return GetCurrentProcessId();
}

} // namespace detail

} // namespace teserra::platform
