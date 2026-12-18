#include "cli.hpp"

#include "pack_builder.hpp"
#include "pack_commands.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>
#include <system_error>
#include <vector>

namespace teserra::pack {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kUsage = "usage: teserra_pack create <directory> <output.tpak>\n"
                                    "       teserra_pack list <pack.tpak>\n"
                                    "       teserra_pack extract <pack.tpak> <directory>\n"
                                    "       teserra_pack verify <pack.tpak>\n";

[[nodiscard]] fs::path pathFromArgument(std::string_view argument) {
    return {std::u8string(reinterpret_cast<const char8_t*>(argument.data()), argument.size())};
}

// What a command needs of the command line, and what it reports to.
struct Invocation {
    std::span<const std::string_view> arguments;
    std::ostream& out;
    std::ostream& err;
};

// A command: how many arguments it takes, and what it does with them. It returns an exit code.
struct Command {
    std::string_view name;
    usize argumentCount;
    int (*run)(const Invocation&);
};

// Prints the error of a failed result and returns the exit code of a pack error.
int reportPackError(const Result<void>& result, std::ostream& err) {
    if (result) {
        return kExitSuccess;
    }
    err << "teserra_pack: error: " << result.error().message << '\n';
    return kExitPackError;
}

int create(const Invocation& call) {
    const fs::path directory = pathFromArgument(call.arguments[0]);
    const fs::path output = pathFromArgument(call.arguments[1]);
    std::error_code ignored;
    fs::remove(output, ignored); // no stale output after a failure

    const Result<std::vector<std::byte>> pack = packDirectory(directory);
    if (!pack) {
        call.err << "teserra_pack: error: " << pack.error().message << '\n';
        return kExitPackError;
    }
    if (output.has_parent_path()) {
        fs::create_directories(output.parent_path(), ignored);
    }
    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(pack->data()), static_cast<std::streamsize>(pack->size()));
    file.close();
    if (!file) {
        call.err << "teserra_pack: error: cannot write '" << call.arguments[1] << "'\n";
        fs::remove(output, ignored);
        return kExitUsageError;
    }
    call.out << "packed " << pack->size() << " bytes into " << call.arguments[1] << '\n';
    return kExitSuccess;
}

int list(const Invocation& call) {
    return reportPackError(listPack(pathFromArgument(call.arguments[0]), call.out), call.err);
}

int extract(const Invocation& call) {
    return reportPackError(
        extractPack(pathFromArgument(call.arguments[0]), pathFromArgument(call.arguments[1]), call.out),
        call.err);
}

int verify(const Invocation& call) {
    return reportPackError(verifyPack(pathFromArgument(call.arguments[0]), call.out), call.err);
}

// One entry per command: a new command is a new line here and a function above.
constexpr std::array<Command, 4> kCommands{{
    {.name = "create", .argumentCount = 2, .run = create},
    {.name = "list", .argumentCount = 1, .run = list},
    {.name = "extract", .argumentCount = 2, .run = extract},
    {.name = "verify", .argumentCount = 1, .run = verify},
}};

} // namespace

int run(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    if (!args.empty() && (args[0] == "-h" || args[0] == "--help")) {
        out << kUsage;
        return kExitSuccess;
    }
    if (args.empty()) {
        err << "teserra_pack: needs a command\n" << kUsage;
        return kExitUsageError;
    }
    const auto command = std::ranges::find(kCommands, args[0], &Command::name);
    if (command == kCommands.end()) {
        err << "teserra_pack: unknown command '" << args[0] << "'\n" << kUsage;
        return kExitUsageError;
    }
    const std::span<const std::string_view> arguments = args.subspan(1);
    if (arguments.size() != command->argumentCount) {
        err << "teserra_pack: '" << command->name << "' takes " << command->argumentCount << " argument"
            << (command->argumentCount == 1 ? "" : "s") << '\n'
            << kUsage;
        return kExitUsageError;
    }
    return command->run({.arguments = arguments, .out = out, .err = err});
}

} // namespace teserra::pack
