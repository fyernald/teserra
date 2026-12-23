// setEnvironmentVariable() on Windows: the variable is in the process's environment block, which a library
// with a C runtime of its own copies when it loads, and in the C runtime that the process's libraries share,
// as the Steam service needs for its app id.

#include "common/environment_os.hpp"
#include <catch2/catch_test_macros.hpp>

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>

#include <array>
#include <cstdlib>
#include <string>

using namespace teserra;
using namespace teserra::platform;

namespace {

// The variable as the environment block has it.
std::wstring fromBlock(const wchar_t* name) {
    std::array<wchar_t, 64> value{};
    const DWORD length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
    return std::wstring(value.data(), length < value.size() ? length : 0);
}

// The variable as the C runtime has it.
std::wstring fromRuntime(const wchar_t* name) {
    wchar_t* value = nullptr;
    usize length = 0;
    if (_wdupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }
    std::wstring copy(value);
    std::free(value); // NOLINT(cppcoreguidelines-no-malloc): _wdupenv_s allocates with malloc
    return copy;
}

} // namespace

TEST_CASE("setEnvironmentVariable: sets and replaces a variable of the process", "[platform][services]") {
    REQUIRE(setEnvironmentVariable("TESERRA_TEST_ENVIRONMENT", "480").has_value());
    CHECK(fromBlock(L"TESERRA_TEST_ENVIRONMENT") == L"480");
    CHECK(fromRuntime(L"TESERRA_TEST_ENVIRONMENT") == L"480");

    REQUIRE(setEnvironmentVariable("TESERRA_TEST_ENVIRONMENT", "\xC3\x9Cn\xC3\xAF").has_value());
    CHECK(fromBlock(L"TESERRA_TEST_ENVIRONMENT") == L"\u00DCn\u00EF");
    CHECK(fromRuntime(L"TESERRA_TEST_ENVIRONMENT") == L"\u00DCn\u00EF");

    SetEnvironmentVariableW(L"TESERRA_TEST_ENVIRONMENT", nullptr);
}
