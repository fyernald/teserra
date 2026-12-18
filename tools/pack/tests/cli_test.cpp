// teserra_pack's command line: creating, listing, extracting and verifying a pack on real files, removing
// stale output on failure, and rejecting bad arguments.

#include "cli.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using Catch::Matchers::ContainsSubstring;

namespace {

namespace fs = std::filesystem;

struct Output {
    int code = 0;
    std::string out;
    std::string err;
};

Output runTool(const std::vector<std::string_view>& args) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = pack::run(args, out, err);
    return {.code = code, .out = out.str(), .err = err.str()};
}

fs::path freshDirectory(const std::string& name) {
    const fs::path directory = fs::path(TESERRA_PACK_TEST_OUTPUT) / name;
    fs::remove_all(directory);
    fs::create_directories(directory);
    return directory;
}

void writeFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string readFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// A directory with a map and a sprite, packed to `<name>.tpak`.
fs::path makePack(const std::string& name) {
    const fs::path directory = freshDirectory(name + "_source");
    std::string map;
    while (map.size() < 2000) {
        map += "{\"tiles\": [1, 2, 3, 4]}\n";
    }
    writeFile(directory / "maps" / "level.tmj", map);
    writeFile(directory / "sprites" / "hero.png", "not really a png");
    const fs::path output = fs::path(TESERRA_PACK_TEST_OUTPUT) / (name + ".tpak");
    const std::string source = directory.string();
    const std::string target = output.string();
    REQUIRE(runTool({"create", source, target}).code == pack::kExitSuccess);
    return output;
}

} // namespace

TEST_CASE("teserra_pack: create writes a pack that list shows", "[pack][cli]") {
    const fs::path output = makePack("cli_list");
    const std::string target = output.string();

    const Output listed = runTool({"list", target});
    REQUIRE(listed.code == pack::kExitSuccess);
    CHECK_THAT(listed.out, ContainsSubstring("maps/level.tmj"));
    CHECK_THAT(listed.out, ContainsSubstring("sprites/hero.png"));
    CHECK_THAT(listed.out, ContainsSubstring("lz4"));
    CHECK_THAT(listed.out, ContainsSubstring("stored"));
    CHECK_THAT(listed.out, ContainsSubstring("2 entries"));
}

TEST_CASE("teserra_pack: extract writes back the files that create packed", "[pack][cli]") {
    const fs::path output = makePack("cli_extract");
    const fs::path extracted = freshDirectory("cli_extract_target");
    const std::string target = output.string();
    const std::string directory = extracted.string();

    const Output result = runTool({"extract", target, directory});
    REQUIRE(result.code == pack::kExitSuccess);
    CHECK(readFile(extracted / "sprites" / "hero.png") == "not really a png");
    CHECK(readFile(extracted / "maps" / "level.tmj") ==
          readFile(fs::path(TESERRA_PACK_TEST_OUTPUT) / "cli_extract_source" / "maps" / "level.tmj"));
}

TEST_CASE("teserra_pack: verify passes for a pack and fails for one that changed", "[pack][cli]") {
    const fs::path output = makePack("cli_verify");
    const std::string target = output.string();
    REQUIRE(runTool({"verify", target}).code == pack::kExitSuccess);

    SECTION("a byte of an entry that changed") {
        std::string bytes = readFile(output);
        // The sprite is stored as it is, so its text is in the file.
        const std::size_t at = bytes.find("not really");
        REQUIRE(at != std::string::npos);
        bytes[at] = 'X';
        std::ofstream(output, std::ios::binary | std::ios::trunc) << bytes;

        const Output result = runTool({"verify", target});
        CHECK(result.code == pack::kExitPackError);
        CHECK_THAT(result.err, ContainsSubstring("sprites/hero.png"));
    }
    SECTION("a file that is not a pack") {
        const fs::path other = fs::path(TESERRA_PACK_TEST_OUTPUT) / "cli_not_a_pack.tpak";
        writeFile(other, "not a pack at all, only text that is long enough to hold a header of a pack file");
        const std::string otherTarget = other.string();

        const Output result = runTool({"verify", otherTarget});
        CHECK(result.code == pack::kExitPackError);
        CHECK_THAT(result.err, ContainsSubstring("cli_not_a_pack.tpak"));
    }
}

TEST_CASE("teserra_pack: a failed create leaves no output", "[pack][cli]") {
    const fs::path output = fs::path(TESERRA_PACK_TEST_OUTPUT) / "cli_stale.tpak";
    writeFile(output, "stale");
    const std::string target = output.string();
    const std::string missing = (fs::path(TESERRA_PACK_TEST_OUTPUT) / "cli_no_directory").string();

    const Output result = runTool({"create", missing, target});
    CHECK(result.code == pack::kExitPackError);
    CHECK_THAT(result.err, ContainsSubstring("cli_no_directory"));
    CHECK_FALSE(fs::exists(output));
}

TEST_CASE("teserra_pack: usage errors exit with 2 and help with 0", "[pack][cli]") {
    CHECK(runTool({}).code == pack::kExitUsageError);
    CHECK(runTool({"pack"}).code == pack::kExitUsageError);
    CHECK(runTool({"create", "directory-only"}).code == pack::kExitUsageError);
    CHECK(runTool({"list"}).code == pack::kExitUsageError);
    CHECK(runTool({"verify", "a.tpak", "b.tpak"}).code == pack::kExitUsageError);
    CHECK_THAT(runTool({"pack"}).err, ContainsSubstring("unknown command 'pack'"));

    const Output help = runTool({"--help"});
    CHECK(help.code == pack::kExitSuccess);
    CHECK_THAT(help.out, ContainsSubstring("teserra_pack create"));
}
