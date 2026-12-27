// The parsers of the Linux files behind systemInfo() (#575); they are portable, so they run on every OS.

#include "common/system_info_os.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::platform::detail;

TEST_CASE("collapseSpaces: one space between words and none at the ends", "[platform][system_info]") {
    CHECK(collapseSpaces("  13th Gen   Intel(R)\tCore(TM) \n") == "13th Gen Intel(R) Core(TM)");
    CHECK(collapseSpaces("AMD Ryzen 7 5700X") == "AMD Ryzen 7 5700X");
    CHECK(collapseSpaces(" \t ").empty());
    CHECK(collapseSpaces("").empty());
}

TEST_CASE("parseOsRelease: PRETTY_NAME, else NAME and VERSION", "[platform][system_info]") {
    SECTION("Ubuntu") {
        const std::string text = "PRETTY_NAME=\"Ubuntu 24.04.1 LTS\"\nNAME=\"Ubuntu\"\nVERSION_ID=\"24.04\"\n"
                                 "VERSION=\"24.04.1 LTS (Noble Numbat)\"\nID=ubuntu\n";
        CHECK(parseOsRelease(text) == "Ubuntu 24.04.1 LTS");
    }
    SECTION("single quotes and no quotes") {
        CHECK(parseOsRelease("PRETTY_NAME='Alpine Linux v3.20'\n") == "Alpine Linux v3.20");
        CHECK(parseOsRelease("PRETTY_NAME=Arch\n") == "Arch");
    }
    SECTION("without PRETTY_NAME the name and the version are joined") {
        CHECK(parseOsRelease("NAME=\"Fedora Linux\"\nVERSION=\"40 (Workstation Edition)\"\n") ==
              "Fedora Linux 40 (Workstation Edition)");
        CHECK(parseOsRelease("NAME=Arch Linux\n") == "Arch Linux");
    }
    SECTION("nothing usable") {
        CHECK(parseOsRelease("").empty());
        CHECK(parseOsRelease("ID=ubuntu\nPRETTY_NAME=\"\"\n").empty());
    }
}

TEST_CASE("parseCpuModel: the first model name, with single spaces", "[platform][system_info]") {
    SECTION("x86") {
        const std::string text =
            "processor\t: 0\nvendor_id\t: GenuineIntel\n"
            "model name\t: 13th Gen Intel(R) Core(TM)   i5-13420H\ncpu MHz\t\t: 2100.0\n\n"
            "processor\t: 1\nmodel name\t: another\n";
        CHECK(parseCpuModel(text) == "13th Gen Intel(R) Core(TM) i5-13420H");
    }
    SECTION("ARM boards name the hardware or the model") {
        CHECK(parseCpuModel("processor\t: 0\nHardware\t: BCM2835\nModel\t\t: Raspberry Pi 4\n") == "BCM2835");
        CHECK(parseCpuModel("processor\t: 0\nModel\t\t: Raspberry Pi 4 Model B\n") ==
              "Raspberry Pi 4 Model B");
    }
    SECTION("no name") {
        CHECK(parseCpuModel("processor\t: 0\nBogoMIPS\t: 48.00\n").empty());
        CHECK(parseCpuModel("").empty());
    }
}

TEST_CASE("parseMemTotalBytes: MemTotal in kibibytes made bytes", "[platform][system_info]") {
    CHECK(parseMemTotalBytes("MemTotal:       16318464 kB\nMemFree:         1234567 kB\n") ==
          u64{16318464} * 1024);
    CHECK(parseMemTotalBytes("MemFree: 12 kB\n") == 0);
    CHECK(parseMemTotalBytes("MemTotal: lots kB\n") == 0);
    CHECK(parseMemTotalBytes("MemTotal: 100 MB\n") == 0);
    CHECK(parseMemTotalBytes("") == 0);
}

TEST_CASE("parseStatmResidentBytes: the second number of /proc/self/statm, in pages",
          "[platform][system_info]") {
    CHECK(parseStatmResidentBytes("10950 3021 1024 34 0 2810 0\n", 4096) == u64{3021} * 4096);
    CHECK(parseStatmResidentBytes("  7  2 ", 16384) == u64{2} * 16384);
    CHECK(parseStatmResidentBytes("10950", 4096) == 0);
    CHECK(parseStatmResidentBytes("10950 x", 4096) == 0);
    CHECK(parseStatmResidentBytes("", 4096) == 0);
}
