// The pack tool's packing: which files are stored as they are, and the same bytes for the same files.

#include "pack_builder.hpp"

#include <teserra/assets/pack_file.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using Catch::Matchers::ContainsSubstring;

namespace {

namespace fs = std::filesystem;

// A new empty directory for one test.
fs::path freshDirectory(const std::string& name) {
    const fs::path directory = fs::path(TESERRA_PACK_TEST_OUTPUT) / name;
    fs::remove_all(directory);
    fs::create_directories(directory);
    return directory;
}

void writeFile(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Text that LZ4 compresses well.
std::string repetitive() {
    std::string text;
    while (text.size() < 4000) {
        text += "{\"tiles\": [1, 2, 3, 4], \"name\": \"level\"}\n";
    }
    return text;
}

// Opens the pack `bytes` on an in-memory file system.
assets::PackFile open(const std::vector<std::byte>& bytes) {
    test::MemoryFileSystem files;
    files.addFile("/pack.tpak", bytes);
    Result<assets::PackFile> opened = assets::PackFile::open(files, "/pack.tpak");
    REQUIRE(opened.has_value());
    return std::move(*opened);
}

} // namespace

TEST_CASE("pack: compressed formats are told by their extension", "[pack][builder]") {
    CHECK(pack::isCompressedFormat("sprites/hero.png"));
    CHECK(pack::isCompressedFormat("sprites/HERO.PNG"));
    CHECK(pack::isCompressedFormat("audio/theme.ogg"));
    CHECK(pack::isCompressedFormat("fonts/body.ttf"));
    CHECK_FALSE(pack::isCompressedFormat("maps/level.tmj"));
    CHECK_FALSE(pack::isCompressedFormat("png"));
    CHECK_FALSE(pack::isCompressedFormat("notes.png.txt"));
}

TEST_CASE("pack: packs every file below a directory", "[pack][builder]") {
    const fs::path directory = freshDirectory("builder_all");
    writeFile(directory / "maps" / "level.tmj", repetitive());
    writeFile(directory / "sprites" / "hero.png", repetitive());
    writeFile(directory / "audio" / "theme.ogg", repetitive());
    writeFile(directory / "audio" / "theme.ogg.asset.json", R"({"stream": true})");
    writeFile(directory / "audio" / "click.wav", repetitive());
    writeFile(directory / "audio" / "voice.wav", repetitive());
    writeFile(directory / "audio" / "voice.wav.tmeta", R"({"stream": true})");
    writeFile(directory / "audio" / "wind.wav", repetitive());
    writeFile(directory / "audio" / "wind.wav.asset.json", R"({"stream": true})");

    const Result<std::vector<std::byte>> bytes = pack::packDirectory(directory);
    REQUIRE(bytes.has_value());
    assets::PackFile opened = open(*bytes);

    REQUIRE(opened.entries().size() == 9);
    // Paths are relative with '/'.
    REQUIRE(opened.find("maps/level.tmj") != nullptr);
    CHECK(opened.find("maps/level.tmj")->codec == assets::PackCodec::Lz4);
    // Compressed formats stay as they are.
    CHECK(opened.find("sprites/hero.png")->codec == assets::PackCodec::Stored);
    CHECK(opened.find("audio/theme.ogg")->codec == assets::PackCodec::Stored);
    // A sidecar, or one with its name from before ADR-0039, marks a streamed file, which stays stored;
    // another file of the folder is compressed.
    CHECK(opened.find("audio/voice.wav")->codec == assets::PackCodec::Stored);
    CHECK(opened.find("audio/wind.wav")->codec == assets::PackCodec::Stored);
    CHECK(opened.find("audio/click.wav")->codec == assets::PackCodec::Lz4);
    // The sidecars are files of the pack, since the loaders read them.
    CHECK(opened.find("audio/voice.wav.tmeta") != nullptr);
    CHECK(opened.verify());
}

TEST_CASE("pack: the same files give the same bytes", "[pack][builder]") {
    const fs::path first = freshDirectory("builder_same_a");
    const fs::path second = freshDirectory("builder_same_b");
    // Written in another order, which the pack does not show.
    writeFile(first / "a.txt", "one");
    writeFile(first / "b.txt", "two");
    writeFile(second / "b.txt", "two");
    writeFile(second / "a.txt", "one");

    const Result<std::vector<std::byte>> one = pack::packDirectory(first);
    const Result<std::vector<std::byte>> two = pack::packDirectory(second);
    REQUIRE(one.has_value());
    CHECK(one == two);
}

TEST_CASE("pack: errors name what is wrong", "[pack][builder]") {
    SECTION("a directory that does not exist") {
        const Result<std::vector<std::byte>> bytes =
            pack::packDirectory(fs::path(TESERRA_PACK_TEST_OUTPUT) / "no_such_directory");
        REQUIRE_FALSE(bytes.has_value());
        CHECK(bytes.error().code == ErrorCode::NotFound);
        CHECK_THAT(bytes.error().message, ContainsSubstring("no_such_directory"));
    }
    SECTION("a sidecar that is not valid") {
        const fs::path directory = freshDirectory("builder_bad_sidecar");
        writeFile(directory / "theme.ogg", "ogg");
        writeFile(directory / "theme.ogg.asset.json", "{not json");

        const Result<std::vector<std::byte>> bytes = pack::packDirectory(directory);
        REQUIRE_FALSE(bytes.has_value());
        CHECK(bytes.error().code == ErrorCode::InvalidData);
        CHECK_THAT(bytes.error().message, ContainsSubstring("theme.ogg.asset.json"));
    }
}

TEST_CASE("pack: a .tmeta sidecar wins over an old .asset.json one", "[pack][builder]") {
    const fs::path directory = freshDirectory("builder_both_sidecars");
    writeFile(directory / "theme.wav", repetitive());
    writeFile(directory / "theme.wav.tmeta", R"({"stream": false})");
    writeFile(directory / "theme.wav.asset.json", R"({"stream": true})");

    const Result<std::vector<std::byte>> bytes = pack::packDirectory(directory);
    REQUIRE(bytes.has_value());
    const assets::PackFile opened = open(*bytes);
    CHECK(opened.find("theme.wav")->codec == assets::PackCodec::Lz4);
}
