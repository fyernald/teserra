// systemInfo() reads the machine this test runs on (#575), and describeSystem() writes it as a line.

#include <teserra/platform/system_info.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace teserra;
using namespace teserra::platform;
using Catch::Matchers::ContainsSubstring;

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
    SECTION("everything") {
        const SystemInfo info{.osName = "Ubuntu 24.04.1 LTS",
                              .cpuName = "AMD Ryzen 7 5700X",
                              .logicalCores = 16,
                              .memoryBytes = u64{31} * 1024 * 1024 * 1024 + u64{400} * 1024 * 1024};
        CHECK(describeSystem(info) == "Ubuntu 24.04.1 LTS, AMD Ryzen 7 5700X, 16 logical cores, 31 GB RAM");
    }
    SECTION("memory rounds to the nearest gigabyte") {
        CHECK_THAT(describeSystem({.memoryBytes = u64{8} * 1024 * 1024 * 1024 - 1}),
                   ContainsSubstring("8 GB RAM"));
        CHECK_THAT(describeSystem({.memoryBytes = u64{3} * 1024 * 1024 * 1024 / 2 - 1}),
                   ContainsSubstring("1 GB RAM"));
    }
    SECTION("only the known parts") {
        CHECK(describeSystem({.cpuName = "Some CPU", .logicalCores = 4}) == "Some CPU, 4 logical cores");
        CHECK(describeSystem({}).empty());
    }
}
