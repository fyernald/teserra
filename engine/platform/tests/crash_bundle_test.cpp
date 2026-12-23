// Session files, crash replays and crash bundles (#358, #605): the facts and the input a crashed run left,
// kept with its report and log.

#include <teserra/platform/crash_bundle.hpp>

#include "common/crash_report.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::platform;
using Catch::Matchers::ContainsSubstring;

namespace fs = std::filesystem;

namespace {

// An empty folder of its own in the temporary directory, removed with it.
class TempFolder {
public:
    TempFolder() {
        // A unique name: each test case is its own ctest process, and they run in parallel under ctest -j.
        m_path = fs::temp_directory_path() /
                 std::format("teserra_crash_bundle_test-{}",
                             std::chrono::steady_clock::now().time_since_epoch().count());
        fs::create_directories(m_path);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    // NOLINTNEXTLINE(bugprone-exception-escape): cleaning up a temporary folder; a bad_alloc may end the test
    ~TempFolder() {
        std::error_code error;
        fs::remove_all(m_path, error);
    }

    [[nodiscard]] const fs::path& path() const { return m_path; }

private:
    fs::path m_path;
};

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

constexpr const char* kReport = "crash-20261211-014500-4242";

} // namespace

TEST_CASE("writeCrashSession: one 'key: value' line a field, replaced by the next call",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    const fs::path directory = folder.path() / "crashes";
    const fs::path file = directory / ("session-" + std::to_string(detail::currentProcessId()) + ".txt");

    REQUIRE(writeCrashSession(directory, std::array{CrashSessionField{"version", "0.3.5"},
                                                    CrashSessionField{"machine", "Windows 11, 12 cores"}})
                .has_value());
    CHECK(read(file) == "version: 0.3.5\nmachine: Windows 11, 12 cores\n");

    SECTION("a later call writes all the fields again") {
        REQUIRE(writeCrashSession(directory, std::array{CrashSessionField{"gpu", "Test GPU"}}).has_value());
        CHECK(read(file) == "gpu: Test GPU\n");
    }
    SECTION("line breaks and a colon in a key cannot break the format") {
        REQUIRE(
            writeCrashSession(directory, std::array{CrashSessionField{"a:b\nc", "one\r\ntwo"}}).has_value());
        CHECK(read(file) == "a b c: one  two\n");
    }
    SECTION("endCrashSession removes it, and does nothing when there is none") {
        endCrashSession(directory);
        CHECK_FALSE(fs::exists(file));
        endCrashSession(directory);
        endCrashSession(folder.path() / "missing");
    }
}

TEST_CASE("writeCrashSession: an empty directory is refused", "[platform][crash][bundle]") {
    const auto result = writeCrashSession({}, {});

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("bundleCrashReports: a report, its session and the end of the log make a folder",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    const fs::path directory = folder.path() / "crashes";
    write(directory / (std::string(kReport) + ".dmp"), "dump bytes");
    write(directory / "session-4242.txt", "version: 0.3.5\n");
    write(directory / "session-777.txt", "version: other run\n");
    const fs::path log = folder.path() / "teserra.log";
    write(log, "line one\nline two\nline three\nline four\n");

    SECTION("the whole log when it fits") {
        const auto bundles = bundleCrashReports({.directory = directory, .logFile = log});

        REQUIRE(bundles.has_value());
        REQUIRE(bundles->size() == 1);
        const CrashBundle& bundle = bundles->front();
        CHECK(bundle.name == kReport);
        CHECK(bundle.directory == directory / "pending" / kReport);
        CHECK(read(bundle.directory / "report.dmp") == "dump bytes");
        CHECK(read(bundle.directory / "session.txt") == "version: 0.3.5\n");
        CHECK(read(bundle.directory / "log.txt") == "line one\nline two\nline three\nline four\n");
        // Moved, not copied; the session of another process stays.
        CHECK_FALSE(fs::exists(directory / (std::string(kReport) + ".dmp")));
        CHECK_FALSE(fs::exists(directory / "session-4242.txt"));
        CHECK(fs::exists(directory / "session-777.txt"));
    }
    SECTION("only the end of a long log, from the start of a line") {
        const auto bundles = bundleCrashReports({.directory = directory, .logFile = log, .logTailBytes = 20});

        REQUIRE(bundles.has_value());
        REQUIRE(bundles->size() == 1);
        // The last 20 bytes are "ine three\nline four\n"; the cut line is left out.
        CHECK(read(bundles->front().directory / "log.txt") == "line four\n");
    }
    SECTION("the bundle is listed again until something takes it away") {
        REQUIRE(bundleCrashReports({.directory = directory, .logFile = log}).has_value());

        const auto again = bundleCrashReports({.directory = directory, .logFile = log});

        REQUIRE(again.has_value());
        REQUIRE(again->size() == 1);
        CHECK(again->front().name == kReport);
        CHECK(read(again->front().directory / "report.dmp") == "dump bytes");
    }
}

TEST_CASE("bundleCrashReports: without a session or a log the report is still bundled",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    write(folder.path() / "crash-20261211-014500-4242.txt", "SIGSEGV");

    const auto bundles =
        bundleCrashReports({.directory = folder.path(), .logFile = folder.path() / "no-such.log"});

    REQUIRE(bundles.has_value());
    REQUIRE(bundles->size() == 1);
    CHECK(read(bundles->front().directory / "report.txt") == "SIGSEGV");
    CHECK_FALSE(fs::exists(bundles->front().directory / "session.txt"));
    CHECK_FALSE(fs::exists(bundles->front().directory / "log.txt"));
}

TEST_CASE("bundleCrashReports: bundles come oldest first, and only crash reports are bundled",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    write(folder.path() / "crash-20261212-000000-9.dmp", "newer");
    write(folder.path() / "crash-20261201-120000-8.txt", "older");
    write(folder.path() / "crash-notes.txt", "not a report");
    write(folder.path() / "crash-20261211-014500-x.txt", "no process id");
    write(folder.path() / "crash-2026121-014500-4.txt", "short date");
    write(folder.path() / "other.dmp", "not a report");
    write(folder.path() / "crash-20261211-014500-5.log", "wrong extension");

    const auto bundles = bundleCrashReports({.directory = folder.path()});

    REQUIRE(bundles.has_value());
    REQUIRE(bundles->size() == 2);
    CHECK((*bundles)[0].name == "crash-20261201-120000-8");
    CHECK((*bundles)[1].name == "crash-20261212-000000-9");
    CHECK(fs::exists(folder.path() / "crash-notes.txt"));
    CHECK(fs::exists(folder.path() / "other.dmp"));
}

TEST_CASE("bundleCrashReports: the session this process wrote goes with a report of this process",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    const fs::path directory = folder.path() / "crashes";
    REQUIRE(writeCrashSession(directory, std::array{CrashSessionField{"run", "this one"}}).has_value());
    write(directory / ("crash-20261211-014500-" + std::to_string(detail::currentProcessId()) + ".txt"), "x");

    const auto bundles = bundleCrashReports({.directory = directory});

    REQUIRE(bundles.has_value());
    REQUIRE(bundles->size() == 1);
    CHECK(read(bundles->front().directory / "session.txt") == "run: this one\n");
}

TEST_CASE("bundleCrashReports: a session nobody claimed is removed once it is old",
          "[platform][crash][bundle]") {
    const TempFolder folder;
    write(folder.path() / "session-100.txt", "old run");
    write(folder.path() / "session-200.txt", "recent run");
    fs::last_write_time(folder.path() / "session-100.txt",
                        fs::file_time_type::clock::now() - std::chrono::hours{24 * 30});

    const auto bundles = bundleCrashReports({.directory = folder.path()});

    REQUIRE(bundles.has_value());
    CHECK(bundles->empty());
    CHECK_FALSE(fs::exists(folder.path() / "session-100.txt"));
    CHECK(fs::exists(folder.path() / "session-200.txt"));
}

TEST_CASE("bundleCrashReports: a missing directory has no reports and an empty one is refused",
          "[platform][crash][bundle]") {
    const TempFolder folder;

    const auto missing = bundleCrashReports({.directory = folder.path() / "nothing"});
    REQUIRE(missing.has_value());
    CHECK(missing->empty());

    const auto empty = bundleCrashReports({});
    REQUIRE_FALSE(empty.has_value());
    CHECK(empty.error().code == ErrorCode::InvalidArgument);
}

namespace {

std::vector<std::byte> readBytes(const fs::path& file) {
    const std::string text = read(file);
    std::vector<std::byte> bytes(text.size());
    std::ranges::transform(text, bytes.begin(), [](char c) { return static_cast<std::byte>(c); });
    return bytes;
}

fs::path ownReplay(const fs::path& directory) {
    return directory / ("replay-" + std::to_string(detail::currentProcessId()) + ".trpl");
}

} // namespace

TEST_CASE("CrashReplayWriter: the frames written so far read back as a replay", "[platform][crash][replay]") {
    const TempFolder folder;
    const fs::path directory = folder.path() / "crashes";
    auto writer = CrashReplayWriter::open(directory, {.seed = 7, .game = "Test", .engine = "1.0"});
    REQUIRE(writer.has_value());
    CHECK(writer->path() == ownReplay(directory));

    const std::array<Event, 2> first{KeyChanged{.key = Key::Space, .down = true, .repeat = false},
                                     WindowResized{}};
    CHECK(writer->writeFrame(std::chrono::milliseconds{16}, first));
    CHECK(writer->writeFrame(std::chrono::milliseconds{17}, {}, true));
    CHECK(writer->frameCount() == 2);

    // Read while it is still open, as a crash leaves it.
    const auto replay = parseReplay(readBytes(writer->path()));
    REQUIRE(replay.has_value());
    CHECK(replay->header.seed == 7);
    CHECK(replay->header.game == "Test");
    REQUIRE(replay->frames.size() == 2);
    CHECK(replay->frames[0].delta == std::chrono::milliseconds{16});
    CHECK(replay->frames[0].events.size() == 1); // the resize is the machine's, not the player's
    CHECK(replay->frames[1].events.empty());
    CHECK(replay->frames[1].stateHashes.empty());
    CHECK_FALSE(replay->frames[0].overlayActive);
    CHECK(replay->frames[1].overlayActive); // an overlay open in that frame
}

TEST_CASE("CrashReplayWriter: an empty directory is refused", "[platform][crash][replay]") {
    CHECK_FALSE(CrashReplayWriter::open({}, {}).has_value());
}

TEST_CASE("Crash replays: a normal end removes it, a crash puts it in the bundle",
          "[platform][crash][replay]") {
    const TempFolder folder;
    const fs::path directory = folder.path() / "crashes";
    {
        auto writer = CrashReplayWriter::open(directory, {.seed = 1, .game = "Test", .engine = "1.0"});
        REQUIRE(writer.has_value());
        CHECK(writer->writeFrame(std::chrono::milliseconds{16}, {}));
    }
    REQUIRE(fs::exists(ownReplay(directory)));

    SECTION("the run ended") {
        endCrashSession(directory);
        CHECK_FALSE(fs::exists(ownReplay(directory)));
    }
    SECTION("the run crashed") {
        write(directory / ("crash-20261211-014500-" + std::to_string(detail::currentProcessId()) + ".txt"),
              "SIGSEGV");
        const auto bundles = bundleCrashReports({.directory = directory});
        REQUIRE(bundles.has_value());
        REQUIRE(bundles->size() == 1);
        const auto replay = parseReplay(readBytes(bundles->front().directory / "replay.trpl"));
        REQUIRE(replay.has_value());
        CHECK(replay->frames.size() == 1);
        CHECK_FALSE(fs::exists(ownReplay(directory)));
    }
}

TEST_CASE("bundleCrashReports: a replay nobody claimed is removed once it is old",
          "[platform][crash][replay]") {
    const TempFolder folder;
    write(folder.path() / "replay-100.trpl", "old run");
    write(folder.path() / "replay-200.trpl", "recent run");
    fs::last_write_time(folder.path() / "replay-100.trpl",
                        fs::file_time_type::clock::now() - std::chrono::hours{24 * 30});

    REQUIRE(bundleCrashReports({.directory = folder.path()}).has_value());
    CHECK_FALSE(fs::exists(folder.path() / "replay-100.trpl"));
    CHECK(fs::exists(folder.path() / "replay-200.trpl"));
}
