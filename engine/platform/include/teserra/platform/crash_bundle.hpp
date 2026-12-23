#pragma once

// What a crash report needs besides the dump (#358, docs/architecture/platform-abstraction.md#crash-bundles):
// facts about the run that crashed, and the end of its log, kept together for the next start to send or read.
//
//   const auto directory = userData / "crashes";
//   // At start, so that a report of this run can say what ran:
//   const std::array fields{CrashSessionField{"version", "0.3.5"}, CrashSessionField{"gpu", gpuName}};
//   platform::writeCrashSession(directory, fields);
//   // At a normal exit:
//   platform::endCrashSession(directory);
//   // At the next start, each crash of an earlier run becomes a folder:
//   const auto bundles = platform::bundleCrashReports({.directory = directory, .logFile = log});
//   for (const platform::CrashBundle& crash : bundles.value()) {
//       TESERRA_LOG_WARN(LogCategory::App, "The last run crashed: {}", crash.name);
//   }
//
// A crash handler cannot gather facts while the process falls apart, so they are written ahead, to
// `session-<process id>.txt`, and a run that ends normally removes the file. A run may also write its input
// as it goes, to `replay-<process id>.trpl` (CrashReplayWriter). What is left of a crashed run is its report
// (`crash-<time>-<process id>.<dmp|txt>`, installCrashHandler), its session file and its replay; the bundle
// puts those with the tail of the log in `<directory>/pending/<report name>/`.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/event.hpp>
#include <teserra/platform/replay.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace teserra::platform {

/// One line of a session file, "key: value". A key has no colon or line break; a value has no line break
/// (they are replaced by spaces).
struct CrashSessionField {
    /// The name of the field, one word.
    std::string key;
    /// The text of the field, on one line.
    std::string value;
};

/// Writes "session-PID.txt", PID being the process id, into `directory` (created if missing), one field a
/// line, replacing the file of an earlier call, so facts learned later (the GPU) can be added by writing them
/// all again. Fails with InvalidArgument for an empty directory and with IoFailure if the file cannot be
/// written.
[[nodiscard]] Result<void> writeCrashSession(const std::filesystem::path& directory,
                                             std::span<const CrashSessionField> fields);

/// Removes this process's session file and replay: the run ended without crashing. Does nothing for files
/// there are none of, and never throws, so a destructor may call it. Close the CrashReplayWriter first: an
/// open file may not be removed.
void endCrashSession(const std::filesystem::path& directory) noexcept;

/// Writes the input of the running process, frame by frame, to "replay-PID.trpl" in the crash directory: an
/// open-ended replay (kOpenEndedReplay) whose every frame reaches the operating system as it is written, so
/// the bundle of a crash holds a replay that plays the run up to the frame that crashed (a power loss may
/// lose the end). It keeps no state hashes: a frame is written before it runs.
///
///     auto replay = CrashReplayWriter::open(directory, {.seed = seed, .game = title, .engine = version});
///     replay->writeFrame(delta, events, overlay);   // each frame, before it runs
class CrashReplayWriter { // NOLINT(bugprone-exception-escape): MSVC's std::ofstream may throw as it moves
public:
    /// Starts this process's file with `header`, replacing one of an earlier call. Fails with
    /// InvalidArgument for an empty directory and with IoFailure if the directory or the file cannot be
    /// written.
    [[nodiscard]] static Result<CrashReplayWriter> open(const std::filesystem::path& directory,
                                                        const ReplayHeader& header);

    /// Appends a frame of length `delta` with the replay events of `events`, in which a service's overlay was
    /// open if `overlayActive`. Returns false, and writes no more frames, once a write failed.
    bool writeFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                    bool overlayActive = false);

    /// The frames written.
    [[nodiscard]] usize frameCount() const noexcept { return m_frames; }
    /// The file being written.
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    CrashReplayWriter(std::filesystem::path path, std::ofstream stream)
        : m_path(std::move(path)), m_stream(std::move(stream)) {}

    std::filesystem::path m_path;
    std::ofstream m_stream;
    std::vector<std::byte> m_bytes; // the frame being written; reused
    usize m_frames = 0;
};

/// What bundleCrashReports() reads and how it treats it.
struct CrashBundleDesc {
    /// The directory of installCrashHandler and writeCrashSession.
    std::filesystem::path directory;
    /// The log file of the run, whose last `logTailBytes` go into each bundle; empty or missing for none.
    std::filesystem::path logFile{};
    /// How many bytes from the end of the log file a bundle keeps.
    usize logTailBytes = usize{64} * 1024;
    /// A session file or replay with no crash report is of a run that was killed or lost power; it is removed
    /// after this long, so that they do not pile up.
    std::chrono::hours staleSessionAge{24 * 7};
};

/// A crash report, its session file and the end of the log, in one folder that can be sent.
struct CrashBundle {
    /// The folder "pending/NAME" of the directory, with "report.dmp" or "report.txt", "session.txt" (if the
    /// run wrote one), "replay.trpl" (if it wrote one, CrashReplayWriter) and "log.txt" (if there was a log).
    std::filesystem::path directory;
    /// The report's name without extension: "crash-" and the UTC date and time (yyyymmdd-hhmmss), a dash and
    /// the process id.
    std::string name;
};

/// Makes a bundle of every crash report in `desc.directory` that has none yet, moving the report and the
/// session file and replay of its process into it, and returns the bundles oldest first (also those of an
/// earlier call that nothing has taken away yet: the folders of `pending/`). A report that cannot be moved
/// stays and is tried again next time. Fails with InvalidArgument for an empty directory; a missing directory
/// has no reports.
[[nodiscard]] Result<std::vector<CrashBundle>> bundleCrashReports(const CrashBundleDesc& desc);

} // namespace teserra::platform
