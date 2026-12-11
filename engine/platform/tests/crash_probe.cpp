// Installs the crash handler and crashes as its first argument asks; the crash handler tests (#554) expect
// the "Crash report: <path>" line, which is only printed once a non-empty report exists.
//
//   teserra_abort_platform_crash_handler_<kind> <null-write|abort|fatal|stack-overflow> <directory>

#include "crash_probe.hpp"

#include <teserra/core/assert.hpp>
#include <teserra/platform/crash_handler.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

// Volatile, so the compiler can neither drop the write nor turn the recursion into a loop.
int* volatile nullTarget = nullptr;
unsigned long long recurse(unsigned long long depth);
unsigned long long (*volatile recurseThrough)(unsigned long long) = recurse;

unsigned long long recurse(unsigned long long depth) {
    std::array<volatile char, 1024> frame{};
    frame[0] = static_cast<char>(depth);
    return recurseThrough(depth + 1) + static_cast<unsigned char>(frame[0]);
}

} // namespace

// A test program: an exception escaping main ends it, and its test fails.
int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    disableCrashDialogs();
    if (argc != 3) {
        std::fputs("usage: crash_probe <null-write|abort|fatal|stack-overflow> <directory>\n", stderr);
        return 2;
    }
    if (auto installed = teserra::platform::installCrashHandler({.directory = argv[2]}); !installed) {
        std::fprintf(stderr, "installCrashHandler failed: %s\n", installed.error().message.c_str());
        return 2;
    }

    const std::string_view kind = argv[1];
    if (kind == "null-write") {
        *nullTarget = 1;
    } else if (kind == "abort") {
        std::abort();
    } else if (kind == "fatal") {
        TESERRA_FATAL("crash probe");
    } else if (kind == "stack-overflow") {
        return static_cast<int>(recurse(0));
    }
    std::fputs("crash_probe: no crash\n", stderr);
    return 0;
}
