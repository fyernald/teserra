#pragma once

// Crash capture (#554, docs/architecture/platform-abstraction.md#crash-capture): when the process crashes, a
// report is written to a directory, for finding the cause later. On Windows it is a minidump of the crash
// (crash-<UTC time>-<process id>.dmp, opened with a debugger and the build's symbols); on Linux a text file
// with the signal and a backtrace (.txt). Once written, "Crash report: <path>" goes to stderr.
//
//   if (auto installed = platform::installCrashHandler({.directory = userData / "crashes"}); !installed) {
//       TESERRA_LOG_WARN(LogCategory::Platform, "No crash reports: {}", installed.error());
//   }
//
// Caught: access violations and segmentation faults, stack overflows, illegal instructions, arithmetic
// faults, and abort(), which failed assertions (with the default handler) and std::terminate end in. Not
// caught, because no handler runs: fast fails (__fastfail, /GS buffer checks), SIGKILL, and crashes under a
// debugger, which stops at them instead.

#include <teserra/core/result.hpp>

#include <filesystem>

namespace teserra::platform {

/// Where crash reports go.
struct CrashHandlerDesc {
    /// The directory reports are written to; created if it does not exist.
    std::filesystem::path directory;
};

/// Installs the process's crash handler, which writes a report into `desc.directory` when the process
/// crashes and then lets it end as it would have. Call it once, on the main thread, before other threads
/// start; calling it again only changes the directory. Fails with InvalidArgument for an empty directory and
/// with IoFailure if it cannot be created.
[[nodiscard]] Result<void> installCrashHandler(const CrashHandlerDesc& desc);

} // namespace teserra::platform
