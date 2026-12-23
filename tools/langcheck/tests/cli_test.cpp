// teserra_langcheck's command line (#594): passes complete tables, fails on a missing key, a table that does
// not read and two tables of one language, honors --allow-missing, and rejects bad arguments.

#include "cli.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_capture.hpp>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;

namespace {

namespace fs = std::filesystem;

struct Outcome {
    int code = -1;
    std::string errors;
};

Outcome runTool(const std::vector<std::string>& args) {
    const std::vector<std::string_view> views(args.begin(), args.end());
    std::ostringstream out;
    std::ostringstream err;
    const int code = langcheck::run(views, out, err);
    return {code, err.str()};
}

/// The folder of the running test case below the test output: ctest runs the cases at once, and two cases
/// that wrote the same file there could each read the other's half-written table.
fs::path caseFolder() {
    std::string name = Catch::getResultCapture().getCurrentTestName();
    for (char& each : name) {
        if (std::isalnum(static_cast<unsigned char>(each)) == 0) {
            each = '_';
        }
    }
    return fs::path(TESERRA_LANGCHECK_TEST_OUTPUT) / name;
}

/// Writes `json` to <output>/<test case>/<name> and gives its path.
std::string table(std::string_view name, std::string_view json) {
    const fs::path path = caseFolder() / name;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << json;
    return path.string();
}

bool has(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

const std::string_view kEnglish =
    R"({"version": 1, "language": "en", "strings": {"play": "Play", "quit": "Quit",
        "items": {"one": "{count} item", "other": "{count} items"}}})";
const std::string_view kFrench =
    R"({"version": 1, "language": "fr", "strings": {"play": "Jouer", "quit": "Quitter",
        "items": {"one": "{count} objet", "other": "{count} objets"}}})";
const std::string_view kGermanWithoutQuit =
    R"({"version": 1, "language": "de", "strings": {"play": "Spielen",
        "items": {"one": "{count} Ding", "other": "{count} Dinge"}}})";

} // namespace

TEST_CASE("teserra_langcheck: complete tables pass quietly", "[langcheck][cli]") {
    const Outcome outcome =
        runTool({"--reference", "en", table("en.tlang", kEnglish), table("fr.tlang", kFrench)});
    CHECK(outcome.code == langcheck::kExitSuccess);
    CHECK(outcome.errors.empty());
}

TEST_CASE("teserra_langcheck: a missing key fails and names the table, the language and the key",
          "[langcheck][cli]") {
    const std::string german = table("de.tlang", kGermanWithoutQuit);
    const Outcome outcome = runTool({"--reference", "en", table("en.tlang", kEnglish), german});
    CHECK(outcome.code == langcheck::kExitIncomplete);
    CHECK(has(outcome.errors, german + ": error: 'de' lacks the key 'quit' of the reference language 'en'"));
}

TEST_CASE("teserra_langcheck: a key allowed to be missing passes, and a stale allowance is a warning",
          "[langcheck][cli]") {
    const std::string english = table("en.tlang", kEnglish);
    const std::string german = table("de.tlang", kGermanWithoutQuit);
    const Outcome allowed = runTool({"--reference", "en", "--allow-missing", "de:quit", english, german});
    CHECK(allowed.code == langcheck::kExitSuccess);
    CHECK(allowed.errors.empty());

    const Outcome stale =
        runTool({"--reference", "en", "--allow-missing", "fr:quit", english, table("fr.tlang", kFrench)});
    CHECK(stale.code == langcheck::kExitSuccess);
    CHECK(has(stale.errors, "warning: --allow-missing fr:quit no longer applies"));
}

TEST_CASE("teserra_langcheck: a table that does not read fails with the reader's reason",
          "[langcheck][cli]") {
    const std::string broken = table("broken.tlang", R"({"version": 1, "language": "fr"})");
    const Outcome outcome = runTool({"--reference", "en", table("en.tlang", kEnglish), broken});
    CHECK(outcome.code == langcheck::kExitIncomplete);
    CHECK(has(outcome.errors, broken + ": error: "));
    CHECK_FALSE(has(outcome.errors, "warning"));
}

TEST_CASE("teserra_langcheck: two tables of one language fail instead of one replacing the other",
          "[langcheck][cli]") {
    const std::string first = table("fr.tlang", kFrench);
    const std::string second = table("fr_copy.tlang", kFrench);
    const Outcome outcome = runTool({"--reference", "en", table("en.tlang", kEnglish), first, second});
    CHECK(outcome.code == langcheck::kExitIncomplete);
    CHECK(has(outcome.errors, second + ": error: 'fr' is also the language of " + first));
}

TEST_CASE("teserra_langcheck: bad arguments and a missing reference are usage errors", "[langcheck][cli]") {
    const std::string english = table("en.tlang", kEnglish);
    CHECK(runTool({english}).code == langcheck::kExitUsageError);             // no reference
    CHECK(runTool({"--reference", "en"}).code == langcheck::kExitUsageError); // no table
    CHECK(runTool({"--reference", "en", "--allow-missing", "de", english}).code ==
          langcheck::kExitUsageError);
    CHECK(runTool({"--reference", "en", "--verbose", english}).code == langcheck::kExitUsageError);
    CHECK(runTool({"--reference", "en", english + ".missing"}).code == langcheck::kExitUsageError);

    const Outcome noReference = runTool({"--reference", "ja", english});
    CHECK(noReference.code == langcheck::kExitUsageError);
    CHECK(has(noReference.errors, "no table is the reference language 'ja'"));
}
