// teserra_pack: packs the files of a directory into a .tpak pack, and lists, extracts and verifies packs
// (ADR-0035). See cli.hpp.

#include "cli.hpp"

#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> args(argv + 1, argv + argc);
        return teserra::pack::run(args, std::cout, std::cerr);
    } catch (...) { // run() reports its own errors; this only covers running out of memory before it
        return teserra::pack::kExitUsageError;
    }
}
