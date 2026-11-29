// teserra_fontc's command line (#380): writes a .tfont that reads back, removes stale output on failure, and
// rejects bad arguments.

#include "cli.hpp"

#include <teserra/renderer/font_data.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;

namespace {

namespace fs = std::filesystem;

int runTool(const std::vector<std::string_view>& args, std::string& errors) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = fontc::run(args, out, err);
    errors = err.str();
    return code;
}

} // namespace

TEST_CASE("teserra_fontc: writes a .tfont", "[fontc][cli]") {
    const fs::path output = fs::path(TESERRA_FONTC_TEST_OUTPUT) / "default.tfont";
    const std::string outputText = output.string();
    std::string errors;
    REQUIRE(runTool({TESERRA_TEST_FONT, "-o", outputText, "--ranges", "65-90"}, errors) ==
            fontc::kExitSuccess);
    std::ifstream file(output, std::ios::binary);
    const std::vector<char> chars((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const Result<renderer::FontData> font =
        renderer::FontData::read({reinterpret_cast<const std::byte*>(chars.data()), chars.size()});
    REQUIRE(font.has_value());
    CHECK(font->glyphs.size() == 26);
}

TEST_CASE("teserra_fontc: a font error exits with 1 and leaves no output", "[fontc][cli]") {
    const fs::path output = fs::path(TESERRA_FONTC_TEST_OUTPUT) / "stale.tfont";
    fs::create_directories(output.parent_path());
    std::ofstream(output) << "stale";
    const fs::path notAFont = fs::path(TESERRA_FONTC_TEST_OUTPUT) / "not_a_font.ttf";
    std::ofstream(notAFont) << "definitely not a font";
    const std::string input = notAFont.string();
    const std::string outputText = output.string();
    std::string errors;
    CHECK(runTool({input, "-o", outputText}, errors) == fontc::kExitFontError);
    CHECK(errors.find("error: Not a TrueType or OpenType font") != std::string::npos);
    CHECK_FALSE(fs::exists(output));
}

TEST_CASE("teserra_fontc: usage errors exit with 2", "[fontc][cli]") {
    std::string errors;
    CHECK(runTool({}, errors) == fontc::kExitUsageError);
    CHECK(runTool({TESERRA_TEST_FONT}, errors) == fontc::kExitUsageError);
    CHECK(runTool({TESERRA_TEST_FONT, "-o", "x.tfont", "--ranges", "z"}, errors) == fontc::kExitUsageError);
    CHECK(runTool({TESERRA_TEST_FONT, "-o", "x.tfont", "--px"}, errors) == fontc::kExitUsageError);
    CHECK(runTool({"a.ttf", "b.ttf", "-o", "x.tfont"}, errors) == fontc::kExitUsageError);
}
