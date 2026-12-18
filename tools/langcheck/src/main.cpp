// teserra_langcheck: checks a game's language tables at build time (#594). See cli.hpp.

#include "cli.hpp"

#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> args(argv + 1, argv + argc);
        return teserra::langcheck::run(args, std::cout, std::cerr);
    } catch (...) { // run() reports its own errors; this only covers running out of memory before it
        return teserra::langcheck::kExitUsageError;
    }
}
