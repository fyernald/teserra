// Pack files: writing a pack, reading its entries back, the same bytes for the same files, and rejecting
// packs that are damaged or not packs.

#include <teserra/assets/pack_file.hpp>

#include <teserra/core/config.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

std::vector<std::byte> bytesOf(std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}

// Text that LZ4 compresses well.
std::vector<std::byte> repetitive(usize size) {
    std::string text;
    while (text.size() < size) {
        text += "{\"tiles\": [1, 2, 3, 4], \"name\": \"level\"}\n";
    }
    text.resize(size);
    return bytesOf(text);
}

// Bytes that LZ4 cannot make smaller: a xorshift sequence.
std::vector<std::byte> noise(usize size) {
    std::vector<std::byte> bytes(size);
    u32 state = 0x9E37'79B9U;
    for (std::byte& byte : bytes) {
        state ^= state << 13U;
        state ^= state >> 17U;
        state ^= state << 5U;
        byte = static_cast<std::byte>(state & 0xFFU);
    }
    return bytes;
}

u64 readNumber(const std::vector<std::byte>& bytes, usize at, usize size) {
    u64 value = 0;
    for (usize index = 0; index < size; ++index) {
        value |= static_cast<u64>(bytes[at + index]) << (8U * index);
    }
    return value;
}

void writeNumber(std::vector<std::byte>& bytes, usize at, usize size, u64 value) {
    for (usize index = 0; index < size; ++index) {
        bytes[at + index] = static_cast<std::byte>((value >> (8U * index)) & 0xFFU);
    }
}

// Where the table of contents starts, from the header.
usize tableOffset(const std::vector<std::byte>& pack) {
    return static_cast<usize>(readNumber(pack, 16, 8));
}

Result<PackFile> openBytes(std::vector<std::byte> pack) {
    test::MemoryFileSystem files;
    files.addFile("/game/assets.tpak", std::move(pack));
    return PackFile::open(files, "/game/assets.tpak");
}

template <typename T>
void requireError(const Result<T>& result, ErrorCode code, std::string_view messagePart) {
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == code);
    CHECK_THAT(result.error().message, ContainsSubstring(std::string(messagePart)));
}

} // namespace

TEST_CASE("PackFile: reads back every file that writePack packed", "[assets][pack_file]") {
    const std::vector<std::byte> level = repetitive(4000);
    const std::vector<std::byte> hero = noise(1000);
    const std::vector<std::byte> music = repetitive(3000);
    const std::array files{
        PackInput{.path = "maps/level.tmj", .bytes = level},
        PackInput{.path = "sprites/hero.png", .bytes = hero},
        PackInput{.path = "audio/theme.ogg", .bytes = music, .compress = false},
        PackInput{.path = "empty.txt", .bytes = {}},
    };
    const Result<std::vector<std::byte>> pack = writePack(files);
    REQUIRE(pack.has_value());

    test::MemoryFileSystem fileSystem;
    fileSystem.addFile("/game/assets.tpak", *pack);
    Result<PackFile> opened = PackFile::open(fileSystem, "/game/assets.tpak");
    REQUIRE(opened.has_value());
    PackFile& packFile = *opened;
    CHECK(packFile.name() == "/game/assets.tpak");

    // Sorted by path, each entry on an aligned offset.
    REQUIRE(packFile.entries().size() == 4);
    CHECK(packFile.entries()[0].path == "audio/theme.ogg");
    CHECK(packFile.entries()[1].path == "empty.txt");
    CHECK(packFile.entries()[2].path == "maps/level.tmj");
    CHECK(packFile.entries()[3].path == "sprites/hero.png");
    for (const PackEntry& entry : packFile.entries()) {
        CHECK(entry.offset % kPackAlignment == 0);
    }

    const PackEntry* levelEntry = packFile.find("maps/level.tmj");
    REQUIRE(levelEntry != nullptr);
    CHECK(levelEntry->codec == PackCodec::Lz4);
    CHECK(levelEntry->size == level.size());
    CHECK(levelEntry->storedSize < level.size());
    CHECK(levelEntry->hash == packContentHash(level));
    // Not compressible, and not to be compressed: both stored as they are.
    CHECK(packFile.find("sprites/hero.png")->codec == PackCodec::Stored);
    CHECK(packFile.find("audio/theme.ogg")->codec == PackCodec::Stored);
    CHECK(packFile.find("audio/theme.ogg")->storedSize == music.size());

    CHECK(packFile.readFile("maps/level.tmj") == level);
    CHECK(packFile.readFile("sprites/hero.png") == hero);
    CHECK(packFile.readFile("audio/theme.ogg") == music);
    CHECK(packFile.readFile("empty.txt") == std::vector<std::byte>{});
    CHECK(packFile.verify());

    CHECK(packFile.find("maps") == nullptr);
    CHECK(packFile.find("Maps/level.tmj") == nullptr);
    requireError(packFile.readFile("maps/missing.tmj"), ErrorCode::NotFound, "maps/missing.tmj");
}

TEST_CASE("writePack: the same files give the same bytes", "[assets][pack_file]") {
    const std::vector<std::byte> first = repetitive(500);
    const std::vector<std::byte> second = noise(300);
    const std::array forward{
        PackInput{.path = "a/first.json", .bytes = first},
        PackInput{.path = "b/second.bin", .bytes = second},
    };
    // The other order, and '\' for '/'.
    const std::array backward{
        PackInput{.path = "b\\second.bin", .bytes = second},
        PackInput{.path = "a/first.json", .bytes = first},
    };
    const Result<std::vector<std::byte>> one = writePack(forward);
    const Result<std::vector<std::byte>> other = writePack(backward);
    REQUIRE(one.has_value());
    REQUIRE(other.has_value());
    CHECK(*one == *other);

    SECTION("a pack without files") {
        const Result<std::vector<std::byte>> empty = writePack({});
        REQUIRE(empty.has_value());
        CHECK(empty->size() == 32);
        const Result<PackFile> opened = openBytes(*empty);
        REQUIRE(opened.has_value());
        CHECK(opened->entries().empty());
    }
}

TEST_CASE("writePack: paths follow the rules of virtual paths", "[assets][pack_file]") {
    const std::vector<std::byte> bytes = bytesOf("x");
    for (const std::string_view path :
         {"", "/root.png", "a//b.png", "a/", "./a.png", "a/../b.png", "C:/a.png"}) {
        INFO(path);
        const std::array files{PackInput{.path = std::string(path), .bytes = bytes}};
        requireError(writePack(files), ErrorCode::InvalidArgument, "Cannot pack");
    }
    SECTION("one path twice, also when spelled with '\\'") {
        const std::array files{
            PackInput{.path = "sprites/hero.png", .bytes = bytes},
            PackInput{.path = "sprites\\hero.png", .bytes = bytes},
        };
        requireError(writePack(files), ErrorCode::InvalidArgument, "'sprites/hero.png' twice");
    }
}

TEST_CASE("PackFile: rejects files that are not valid packs", "[assets][pack_file]") {
    const std::vector<std::byte> level = repetitive(2000);
    const std::vector<std::byte> hero = noise(100);
    const std::array files{
        PackInput{.path = "maps/level.tmj", .bytes = level},
        PackInput{.path = "sprites/hero.png", .bytes = hero},
    };
    const std::vector<std::byte> pack = writePack(files).value();
    REQUIRE(openBytes(pack).has_value());
    const usize table = tableOffset(pack);
    // The fields of the first entry of the table.
    const usize firstOffset = table;
    const usize firstPathLength = table + 32;
    const usize firstCodec = table + 34;

    std::vector<std::byte> damaged = pack;
    std::string_view problem;
    SECTION("too short for a header") {
        damaged.resize(31);
        problem = "fewer than a pack header";
    }
    SECTION("another magic") {
        damaged[0] = std::byte{'Z'};
        problem = "TPAK";
    }
    SECTION("another format version") {
        writeNumber(damaged, 4, 4, 2);
        problem = "format version 2";
    }
    SECTION("a table that does not end the file") {
        damaged.push_back(std::byte{0});
        problem = "does not end the file";
    }
    SECTION("more entries than the table holds") {
        writeNumber(damaged, 8, 4, 100);
        problem = "too short for 100 entries";
    }
    SECTION("fewer entries than the table holds") {
        writeNumber(damaged, 8, 4, 1);
        problem = "longer than its entries";
    }
    SECTION("a path that runs past the table") {
        writeNumber(damaged, firstPathLength, 2, 0xFFFF);
        problem = "truncated";
    }
    SECTION("an unknown codec") {
        writeNumber(damaged, firstCodec, 1, 7);
        problem = "unknown codec 7";
    }
    SECTION("an LZ4 entry larger than its stored bytes can hold") {
        const usize firstSize = table + 8;
        const usize firstStoredSize = table + 16;
        writeNumber(damaged, firstSize, 8, readNumber(pack, firstStoredSize, 8) * 255 + 1);
        problem = "more than its";
    }
    SECTION("an entry inside the header") {
        writeNumber(damaged, firstOffset, 8, 16);
        problem = "outside the pack's data";
    }
    SECTION("an entry that is not aligned") {
        writeNumber(damaged, firstOffset, 8, readNumber(pack, firstOffset, 8) + 1);
        problem = "outside the pack's data";
    }
    SECTION("entries out of order") {
        // "maps/level.tmj" becomes "zaps/level.tmj", after "sprites/hero.png".
        damaged[table + 36] = std::byte{'z'};
        problem = "out of order";
    }
    SECTION("a path that leaves the mount") {
        // "maps/level.tmj" becomes "../s/level.tmj", still before "sprites/hero.png".
        damaged[table + 36] = std::byte{'.'};
        damaged[table + 37] = std::byte{'.'};
        damaged[table + 38] = std::byte{'/'};
        problem = "'.' or '..' component";
    }
    requireError(openBytes(damaged), ErrorCode::InvalidData, problem);
    CHECK_THAT(openBytes(damaged).error().message, ContainsSubstring("/game/assets.tpak"));
}

TEST_CASE("PackFile: a damaged entry does not read as valid content", "[assets][pack_file]") {
    const std::vector<std::byte> level = repetitive(2000);
    const std::vector<std::byte> hero = noise(100);
    const std::array files{
        PackInput{.path = "maps/level.tmj", .bytes = level},
        PackInput{.path = "sprites/hero.png", .bytes = hero},
    };
    std::vector<std::byte> pack = writePack(files).value();
    Result<PackFile> intact = openBytes(pack);
    REQUIRE(intact.has_value());
    const PackEntry levelEntry = *intact->find("maps/level.tmj");
    const PackEntry heroEntry = *intact->find("sprites/hero.png");
    REQUIRE(levelEntry.codec == PackCodec::Lz4);
    REQUIRE(heroEntry.codec == PackCodec::Stored);

    SECTION("a changed byte of a stored entry: the hash tells, in debug builds and in verify()") {
        pack[static_cast<usize>(heroEntry.offset)] ^= std::byte{0xFF};
        Result<PackFile> opened = openBytes(pack);
        REQUIRE(opened.has_value());
        if constexpr (TESERRA_DEBUG_BUILD != 0) {
            requireError(opened->readFile("sprites/hero.png"), ErrorCode::InvalidData, "content hash");
        }
        requireError(opened->verify(), ErrorCode::InvalidData, "sprites/hero.png");
        CHECK(opened->readFile("maps/level.tmj") == level);
    }
    SECTION("an LZ4 block cut short") {
        // One stored byte fewer cannot decompress to the 2000 bytes, though it could hold them.
        REQUIRE(levelEntry.storedSize - 1 >= 2000 / 255 + 1);
        const usize table = tableOffset(pack);
        writeNumber(pack, table + 16, 8, levelEntry.storedSize - 1);
        Result<PackFile> opened = openBytes(pack);
        REQUIRE(opened.has_value());
        requireError(opened->readFile("maps/level.tmj"), ErrorCode::InvalidData, "does not decompress");
        CHECK_THAT(opened->readFile("maps/level.tmj").error().message,
                   ContainsSubstring("/game/assets.tpak"));
    }
}
