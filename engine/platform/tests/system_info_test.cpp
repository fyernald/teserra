// systemInfo() reads the machine this test runs on (#575), and describeSystem() writes it as a line.

#include <teserra/platform/system_info.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::platform;
using Catch::Matchers::ContainsSubstring;

namespace {

// Every member is given, as a designated initializer that skips one fails with -Wmissing-field-initializers.
SystemInfo machine(std::string osName, std::string cpuName, u32 logicalCores, u64 memoryBytes) {
    return {.osName = std::move(osName),
            .cpuName = std::move(cpuName),
            .logicalCores = logicalCores,
            .memoryBytes = memoryBytes};
}

} // namespace

TEST_CASE("systemInfo: names the OS and counts the cores and the memory", "[platform][system_info]") {
    const SystemInfo& info = systemInfo();

    INFO(describeSystem(info));
    CHECK_FALSE(info.osName.empty());
    CHECK(info.logicalCores > 0);
    CHECK(info.memoryBytes > u64{64} * 1024 * 1024);
#if defined(_WIN32) || defined(__x86_64__) || defined(_M_X64)
    CHECK_FALSE(info.cpuName.empty()); // ARM machines may not name theirs
#endif
    CHECK(info.cpuName.find("  ") == std::string::npos);
}

TEST_CASE("systemInfo: is read once", "[platform][system_info]") {
    CHECK(&systemInfo() == &systemInfo());
}

TEST_CASE("describeSystem: one line, leaving out what is unknown", "[platform][system_info]") {
    constexpr u64 kGibibyte = u64{1} << 30;
    SECTION("everything") {
        const SystemInfo info =
            machine("Ubuntu 24.04.1 LTS", "AMD Ryzen 7 5700X", 16, 31 * kGibibyte + kGibibyte / 3);
        CHECK(describeSystem(info) == "Ubuntu 24.04.1 LTS, AMD Ryzen 7 5700X, 16 logical cores, 31 GB RAM");
    }
    SECTION("memory rounds to the nearest gigabyte") {
        CHECK_THAT(describeSystem(machine("", "", 0, 8 * kGibibyte - 1)), ContainsSubstring("8 GB RAM"));
        CHECK_THAT(describeSystem(machine("", "", 0, kGibibyte * 3 / 2 - 1)), ContainsSubstring("1 GB RAM"));
    }
    SECTION("only the known parts") {
        CHECK(describeSystem(machine("", "Some CPU", 4, 0)) == "Some CPU, 4 logical cores");
        CHECK(describeSystem(SystemInfo{}).empty());
    }
}

TEST_CASE("processMemoryBytes: the program's memory, some megabytes and less than the machine's",
          "[platform][system_info]") {
    const u64 used = processMemoryBytes();
    CHECK(used > u64{1} << 20);
    if (systemInfo().memoryBytes != 0) {
        CHECK(used < systemInfo().memoryBytes);
    }
}
