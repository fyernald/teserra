// teserra_fontc: compiles a TrueType / OpenType font into a .tfont MSDF atlas at build time (ADR-0031). See
// cli.hpp.

#include "cli.hpp"

#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> args(argv + 1, argv + argc);
        return teserra::fontc::run(args, std::cout, std::cerr);
    } catch (...) { // run() reports its own errors; this only covers running out of memory before it
        return teserra::fontc::kExitUsageError;
    }
}
