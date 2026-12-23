// Crash bundles (#358): the session file written at start, the replay written as the run goes (#605), and the
// bundle made of a crash report, the session file and replay of the process that crashed and the end of its
// log. Only std::filesystem and streams; the process id
// is the one OS-specific part (src/windows/crash_handler_windows.cpp, src/linux/crash_handler_linux.cpp).

#include <teserra/platform/crash_bundle.hpp>

#include <teserra/core/log.hpp>

#include "common/crash_report.hpp"
#include "common/file_system_paths.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace teserra::platform {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kPendingFolder = "pending";
constexpr std::string_view kSessionPrefix = "session-";
constexpr std::string_view kSessionExtension = ".txt";
constexpr std::string_view kReplayPrefix = "replay-";
constexpr std::string_view kReplayExtension = ".trpl";

std::string sessionFileName(u32 processId) {
    return std::string(kSessionPrefix) + std::to_string(processId) + std::string(kSessionExtension);
}

std::string replayFileName(u32 processId) {
    return std::string(kReplayPrefix) + std::to_string(processId) + std::string(kReplayExtension);
}

// A line of a session file has no line break; a key has no ':' either, which ends it.
std::string cleaned(std::string text, bool isKey) {
    std::ranges::replace_if(
        text, [isKey](char c) { return c == '\n' || c == '\r' || (isKey && c == ':'); }, ' ');
    return text;
}

bool allDigits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

// The process id of "crash-YYYYMMDD-HHMMSS-<process id>" (a report's name without extension), if it is one.
std::optional<u32> reportProcessId(std::string_view stem) {
    constexpr std::string_view kPrefix = "crash-";
    if (!stem.starts_with(kPrefix)) {
        return std::nullopt;
    }
    stem.remove_prefix(kPrefix.size());
    const usize firstDash = stem.find('-');
    const usize secondDash = firstDash == std::string_view::npos ? firstDash : stem.find('-', firstDash + 1);
    if (secondDash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view date = stem.substr(0, firstDash);
    const std::string_view time = stem.substr(firstDash + 1, secondDash - firstDash - 1);
    const std::string_view id = stem.substr(secondDash + 1);
    if (date.size() != 8 || time.size() != 6 || !allDigits(date) || !allDigits(time) || !allDigits(id)) {
        return std::nullopt;
    }
    u32 processId = 0;
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), processId);
    if (error != std::errc{} || end != id.data() + id.size()) {
        return std::nullopt;
    }
    return processId;
}

// The last `maxBytes` of a file, from the start of a line, or nullopt if it cannot be read.
std::optional<std::string> readTail(const fs::path& file, usize maxBytes) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) {
        return std::nullopt;
    }
    const auto size = static_cast<usize>(stream.tellg());
    const usize start = size > maxBytes ? size - maxBytes : 0;
    stream.seekg(static_cast<std::streamoff>(start));
    std::string text(size - start, '\0');
    stream.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<usize>(std::max<std::streamsize>(stream.gcount(), 0)));
    if (start > 0) {
        // The cut is in the middle of a line, perhaps of a UTF-8 character: begin at the next line.
        const usize lineEnd = text.find('\n');
        text.erase(0, lineEnd == std::string::npos ? text.size() : lineEnd + 1);
    }
    return text;
}

bool writeText(const fs::path& file, std::string_view text) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(stream);
}

// Moves `from` to `to`, replacing it; false (and `from` stays) if it cannot.
bool moveFile(const fs::path& from, const fs::path& to) {
    std::error_code error;
    fs::rename(from, to, error);
    return !error;
}

// Bundles one report; false if the report could not be moved (it stays, to be tried again).
bool bundleReport(const fs::path& directory, const fs::path& report, const CrashBundleDesc& desc) {
    const std::string stem = toUtf8(report.stem());
    const fs::path bundle = directory / kPendingFolder / stem;
    std::error_code error;
    fs::create_directories(bundle, error);
    if (error) {
        TESERRA_LOG_WARN(LogCategory::Platform, "Cannot bundle the crash report '{}': {}", toUtf8(report),
                         error.message());
        return false;
    }
    fs::path reportName{"report"};
    reportName += report.extension();
    if (!moveFile(report, bundle / reportName)) {
        fs::remove(bundle, error); // only if empty
        TESERRA_LOG_WARN(LogCategory::Platform, "Cannot move the crash report '{}' into its bundle",
                         toUtf8(report));
        return false;
    }
    if (const std::optional<u32> processId = reportProcessId(stem)) {
        // A report without them is still one.
        const fs::path session = directory / sessionFileName(*processId);
        if (fs::exists(session, error)) {
            static_cast<void>(moveFile(session, bundle / "session.txt"));
        }
        const fs::path replay = directory / replayFileName(*processId);
        if (fs::exists(replay, error)) {
            static_cast<void>(moveFile(replay, bundle / "replay.trpl"));
        }
    }
    if (!desc.logFile.empty()) {
        if (const std::optional<std::string> tail = readTail(desc.logFile, desc.logTailBytes)) {
            static_cast<void>(writeText(bundle / "log.txt", *tail));
        }
    }
    return true;
}

// Removes session files and replays that no crash report claimed in `staleAge`: of a run that was killed.
void removeStaleSessions(const fs::path& directory, std::chrono::hours staleAge) {
    std::error_code error;
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(directory, error); !error && it != fs::directory_iterator{};
         it.increment(error)) {
        const std::string name = toUtf8(it->path().filename());
        if ((name.starts_with(kSessionPrefix) && name.ends_with(kSessionExtension)) ||
            (name.starts_with(kReplayPrefix) && name.ends_with(kReplayExtension))) {
            std::error_code timeError;
            const auto written = fs::last_write_time(it->path(), timeError);
            if (!timeError && now - written > staleAge) {
                fs::remove(it->path(), timeError);
            }
        }
    }
}

} // namespace

Result<void> writeCrashSession(const fs::path& directory, std::span<const CrashSessionField> fields) {
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform, "The crash session directory is empty");
    }
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Platform, "Cannot create the crash directory '{}': {}",
                    toUtf8(directory), error.message());
    }
    std::string text;
    for (const CrashSessionField& field : fields) {
        text += cleaned(field.key, true) + ": " + cleaned(field.value, false) + '\n';
    }
    const fs::path file = directory / sessionFileName(detail::currentProcessId());
    if (!writeText(file, text)) {
        return fail(ErrorCode::IoFailure, Module::Platform, "Cannot write the crash session file '{}'",
                    toUtf8(file));
    }
    return {};
}

void endCrashSession(const fs::path& directory) noexcept {
    try {
        std::error_code error;
        fs::remove(directory / sessionFileName(detail::currentProcessId()), error);
        fs::remove(directory / replayFileName(detail::currentProcessId()), error);
    } catch (...) { // NOLINT(bugprone-empty-catch): the path or the name could not be made; there is no file
                    // to remove
    }
}

Result<CrashReplayWriter> CrashReplayWriter::open(const fs::path& directory, const ReplayHeader& header) {
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform, "The crash replay directory is empty");
    }
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Platform, "Cannot create the crash directory '{}': {}",
                    toUtf8(directory), error.message());
    }
    fs::path path = directory / replayFileName(detail::currentProcessId());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    const std::vector<std::byte> start = serializeReplayHeader(header, kOpenEndedReplay);
    stream.write(reinterpret_cast<const char*>(start.data()), static_cast<std::streamsize>(start.size()));
    stream.flush();
    if (!stream) {
        return fail(ErrorCode::IoFailure, Module::Platform, "Cannot write the crash replay '{}'",
                    toUtf8(path));
    }
    return CrashReplayWriter(std::move(path), std::move(stream));
}

bool CrashReplayWriter::writeFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                                   bool overlayActive) {
    if (!m_stream) {
        return false;
    }
    m_bytes.clear();
    serializeReplayFrame(delta, events, {}, overlayActive, m_bytes);
    m_stream.write(reinterpret_cast<const char*>(m_bytes.data()),
                   static_cast<std::streamsize>(m_bytes.size()));
    // Out of the stream's buffer, so a crash in the frame keeps it.
    m_stream.flush();
    if (!m_stream) {
        TESERRA_LOG_WARN(LogCategory::Platform,
                         "The crash replay '{}' stopped at frame {}: it cannot be written", toUtf8(m_path),
                         m_frames);
        return false;
    }
    ++m_frames;
    return true;
}

Result<std::vector<CrashBundle>> bundleCrashReports(const CrashBundleDesc& desc) {
    if (desc.directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform, "The crash report directory is empty");
    }
    std::vector<CrashBundle> bundles;
    std::error_code error;
    if (!fs::is_directory(desc.directory, error)) {
        return bundles;
    }

    std::vector<fs::path> reports;
    for (fs::directory_iterator it(desc.directory, error); !error && it != fs::directory_iterator{};
         it.increment(error)) {
        const fs::path& path = it->path();
        std::error_code typeError;
        if (it->is_regular_file(typeError) && reportProcessId(toUtf8(path.stem())) &&
            (path.extension() == ".dmp" || path.extension() == ".txt")) {
            reports.push_back(path);
        }
    }
    std::ranges::sort(reports);
    for (const fs::path& report : reports) {
        bundleReport(desc.directory, report, desc);
    }
    removeStaleSessions(desc.directory, desc.staleSessionAge);

    for (fs::directory_iterator it(desc.directory / kPendingFolder, error);
         !error && it != fs::directory_iterator{}; it.increment(error)) {
        std::error_code typeError;
        if (it->is_directory(typeError)) {
            bundles.push_back({.directory = it->path(), .name = toUtf8(it->path().filename())});
        }
    }
    std::ranges::sort(bundles, {}, &CrashBundle::name);
    return bundles;
}

} // namespace teserra::platform
