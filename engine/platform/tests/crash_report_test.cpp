#include "common/crash_report.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

using teserra::usize;
using teserra::platform::detail::crashReportName;
using teserra::platform::detail::prepareCrashDirectory;

namespace {

std::string name(teserra::i64 unixSeconds, teserra::u32 processId, std::string_view extension) {
    std::array<char, 64> buffer{};
    const usize length = crashReportName(buffer, unixSeconds, processId, extension);
    return {buffer.data(), length};
}

} // namespace

TEST_CASE("crash report names carry the UTC time and the process", "[platform][crash]") {
    CHECK(name(0, 7, "dmp") == "crash-19700101-000000-7.dmp");
    CHECK(name(1'765'417'500, 4242, "txt") == "crash-20251211-014500-4242.txt");
    CHECK(name(951'782'400, 1, "dmp") == "crash-20000229-000000-1.dmp"); // a leap day
    CHECK(name(4'102'444'799, 4'294'967'295U, "txt") == "crash-20991231-235959-4294967295.txt");
}

TEST_CASE("a crash report name that does not fit is refused", "[platform][crash]") {
    std::array<char, 28> exact{}; // "crash-19700101-000000-7.dmp" and its terminator
    CHECK(crashReportName(exact, 0, 7, "dmp") == 27);
    CHECK(std::string_view(exact.data()) == "crash-19700101-000000-7.dmp");

    std::array<char, 27> tooShort{};
    tooShort.fill('x');
    CHECK(crashReportName(tooShort, 0, 7, "dmp") == 0);
    CHECK(tooShort[0] == '\0');
}

TEST_CASE("the crash report directory is created and made absolute", "[platform][crash]") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "teserra_crash_report_test";
    std::filesystem::remove_all(root);

    const auto prepared = prepareCrashDirectory(root / "a" / "b");
    REQUIRE(prepared.has_value());
    CHECK(prepared->is_absolute());
    CHECK(std::filesystem::is_directory(*prepared));
    CHECK(prepareCrashDirectory(root / "a" / "b").has_value()); // it exists already

    const auto empty = prepareCrashDirectory({});
    REQUIRE_FALSE(empty.has_value());
    CHECK(empty.error().code == teserra::ErrorCode::InvalidArgument);

    // A directory cannot be made inside a file.
    const std::filesystem::path file = root / "file";
    std::ofstream(file) << "not a directory";
    const auto blocked = prepareCrashDirectory(file / "crashes");
    REQUIRE_FALSE(blocked.has_value());
    CHECK(blocked.error().code == teserra::ErrorCode::IoFailure);

    std::filesystem::remove_all(root);
}
