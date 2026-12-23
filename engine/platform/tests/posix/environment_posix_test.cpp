// setEnvironmentVariable() on Linux: the variable is in the environment the C library gives every library of
// the process, as the Steam service needs for its app id.

#include "common/environment_os.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>

using namespace teserra;
using namespace teserra::platform;

TEST_CASE("setEnvironmentVariable: sets and replaces a variable of the process", "[platform][services]") {
    constexpr const char* kName = "TESERRA_TEST_ENVIRONMENT";

    REQUIRE(setEnvironmentVariable(kName, "480").has_value());
    const char* first = std::getenv(kName); // NOLINT(concurrency-mt-unsafe): the test runs on one thread
    REQUIRE(first != nullptr);
    CHECK(std::string(first) == "480");

    REQUIRE(setEnvironmentVariable(kName, "Ünïcode").has_value());
    const char* second = std::getenv(kName); // NOLINT(concurrency-mt-unsafe): the test runs on one thread
    REQUIRE(second != nullptr);
    CHECK(std::string(second) == "Ünïcode");

    unsetenv(kName); // NOLINT(concurrency-mt-unsafe): the test runs on one thread
}
