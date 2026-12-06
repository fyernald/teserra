// DynamicLibrary: loading the fixture library next to the test executable (dynamic_library_fixture.cpp),
// calling into it, and the errors for what cannot be loaded or found.

#include <teserra/platform/dynamic_library.hpp>

#include <teserra/platform/file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

using namespace teserra;
using namespace teserra::platform;
using Catch::Matchers::ContainsSubstring;

namespace {

// The fixture library's path: it is built into the test executable's directory.
std::string fixturePath() {
    NativeFileSystem fileSystem;
    const Result<std::string> directory = fileSystem.executableDirectory();
    REQUIRE(directory.has_value());
    return *directory + "/" + TESERRA_TEST_LIBRARY_NAME;
}

template <typename T>
void requireError(const Result<T>& result, ErrorCode code, std::string_view messagePart) {
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == code);
    CHECK(result.error().module == Module::Platform);
    CHECK_THAT(result.error().message, ContainsSubstring(std::string(messagePart)));
}

} // namespace

TEST_CASE("DynamicLibrary: a function of a loaded library can be called", "[platform][dynamic_library]") {
    Result<DynamicLibrary> library = DynamicLibrary::open(fixturePath());
    REQUIRE(library.has_value());
    CHECK(library->isOpen());

    SECTION("through a typed pointer") {
        const Result<int (*)(int, int)> add = library->function<int(int, int)>("teserraTestAdd");
        REQUIRE(add.has_value());
        CHECK((*add)(2, 3) == 5);
        CHECK((*add)(-4, 4) == 0);
    }

    SECTION("through the raw address, which also finds a variable") {
        const Result<void*> answer = library->symbol("teserraTestAnswer");
        REQUIRE(answer.has_value());
        CHECK(*static_cast<const int*>(*answer) == 42);
    }
}

TEST_CASE("DynamicLibrary: a library that does not exist is NotFound and the message names it",
          "[platform][dynamic_library]") {
    const std::string path = fixturePath() + ".missing";

    requireError(DynamicLibrary::open(path), ErrorCode::NotFound, path);
}

TEST_CASE("DynamicLibrary: a path that is no valid path is InvalidArgument", "[platform][dynamic_library]") {
    CHECK(DynamicLibrary::open("").error().code == ErrorCode::InvalidArgument);
    CHECK(DynamicLibrary::open(std::string_view("a\0b", 3)).error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("DynamicLibrary: a file that is no library cannot be loaded and the message names it",
          "[platform][dynamic_library]") {
    // A text file next to the test executable.
    NativeFileSystem fileSystem;
    const Result<std::string> directory = fileSystem.executableDirectory();
    REQUIRE(directory.has_value());
    const std::string path = *directory + "/teserra_dynamic_library_test_text.txt";
    const std::string_view text = "this is not a library";
    REQUIRE(fileSystem.writeFile(path, std::as_bytes(std::span(text))));

    const Result<DynamicLibrary> result = DynamicLibrary::open(path);
    std::error_code ignored;
    std::filesystem::remove(std::filesystem::path(std::u8string(path.begin(), path.end())), ignored);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().module == Module::Platform);
    CHECK_THAT(result.error().message, ContainsSubstring(path));
}

TEST_CASE("DynamicLibrary: a symbol the library does not have is NotFound and the message names both",
          "[platform][dynamic_library]") {
    const std::string path = fixturePath();
    Result<DynamicLibrary> library = DynamicLibrary::open(path);
    REQUIRE(library.has_value());

    const Result<void*> missing = library->symbol("teserraTestMissing");

    requireError(missing, ErrorCode::NotFound, "teserraTestMissing");
    CHECK_THAT(missing.error().message, ContainsSubstring(path));
    CHECK(library->symbol("").error().code == ErrorCode::InvalidArgument);
    CHECK(library->symbol(std::string_view("a\0b", 3)).error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("DynamicLibrary: moving hands the library over and leaves the old object closed",
          "[platform][dynamic_library]") {
    Result<DynamicLibrary> opened = DynamicLibrary::open(fixturePath());
    REQUIRE(opened.has_value());

    DynamicLibrary first = std::move(*opened);
    CHECK(first.isOpen());
    CHECK_FALSE(opened->isOpen());
    CHECK(opened->symbol("teserraTestAdd").error().code == ErrorCode::InvalidArgument);
    CHECK(first.symbol("teserraTestAdd").has_value());

    DynamicLibrary second;
    CHECK_FALSE(second.isOpen());
    second = std::move(first);
    CHECK(second.isOpen());
    CHECK_FALSE(first.isOpen()); // NOLINT(bugprone-use-after-move): a moved-from library is defined as closed
    CHECK(second.symbol("teserraTestAdd").has_value());

    // Assigning another library closes the one it replaces; the new one works.
    Result<DynamicLibrary> another = DynamicLibrary::open(fixturePath());
    REQUIRE(another.has_value());
    second = std::move(*another);
    CHECK(second.isOpen());
    CHECK(second.symbol("teserraTestAdd").has_value());
}
