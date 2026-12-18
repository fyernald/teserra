// MountTable: schemes, resolving virtual paths, rejecting paths that would leave their mount, and reading
// files through mounts, whole or in parts.

#include <teserra/assets/mount_table.hpp>

#include <teserra/assets/pack_file.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Matchers::ContainsSubstring;

namespace {

// The error code of `result`, which must have failed.
template <typename T>
ErrorCode errorCode(const Result<T>& result) {
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().module == Module::Assets);
    return result.error().code;
}

std::vector<std::byte> bytesOf(std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}

// A pack of `files` (path, text) at `path`.
void addPack(test::MemoryFileSystem& files, const std::string& path,
             std::initializer_list<std::pair<std::string, std::string>> contents) {
    std::vector<std::vector<std::byte>> bytes;
    std::vector<PackInput> inputs;
    bytes.reserve(contents.size());
    for (const auto& [name, text] : contents) {
        bytes.push_back(bytesOf(text));
        inputs.push_back({.path = name, .bytes = bytes.back(), .compress = false});
    }
    const Result<std::vector<std::byte>> pack = writePack(inputs);
    REQUIRE(pack.has_value());
    files.addFile(path, *pack);
}

} // namespace

TEST_CASE("MountTable: resolves virtual paths below the mounted directory", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    REQUIRE(mounts.mount("engine", "/opt/teserra/engine"));

    CHECK(mounts.size() == 2);
    CHECK(mounts.resolve("assets://hero.png") == "/game/assets/hero.png");
    CHECK(mounts.resolve("assets://sprites/hero.png") == "/game/assets/sprites/hero.png");
    CHECK(mounts.resolve("engine://shaders/sprite.tshader") == "/opt/teserra/engine/shaders/sprite.tshader");
    // The scheme is case-insensitive and '\' separates like '/', as in normalizeAssetPath().
    CHECK(mounts.resolve("ASSETS://sprites\\hero.png") == "/game/assets/sprites/hero.png");
    // Names keep their case (Linux file systems are case-sensitive) and may contain dots.
    CHECK(mounts.resolve("assets://Maps/level.1.tmj") == "/game/assets/Maps/level.1.tmj");
    CHECK(mounts.resolve("assets://.hidden/a..b") == "/game/assets/.hidden/a..b");
}

TEST_CASE("MountTable: directories use '/' without a trailing separator", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "C:\\Games\\Hunt\\assets\\"));
    REQUIRE(mounts.mount("data", "/srv/data//"));
    REQUIRE(mounts.mount("root", "/"));

    CHECK(mounts.directory("assets") == "C:/Games/Hunt/assets");
    CHECK(mounts.directory("Data") == "/srv/data");
    CHECK(mounts.resolve("assets://hero.png") == "C:/Games/Hunt/assets/hero.png");
    CHECK(mounts.resolve("root://etc/game.cfg") == "/etc/game.cfg");
    CHECK_FALSE(mounts.directory("engine").has_value());
}

TEST_CASE("MountTable: schemes are letters, digits, '-' and '_', starting with a letter",
          "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    CHECK(mounts.mount("assets", "/a"));
    CHECK(mounts.mount("Mod_2-extra", "/b"));
    CHECK(mounts.directory("mod_2-extra") == "/b");

    for (const std::string_view scheme : {"", "2d", "-mod", "my mod", "assets:", "a/b", "a.b", "\xC3\xA9"}) {
        CAPTURE(scheme);
        const Result<void> mounted = mounts.mount(scheme, "/c");
        CHECK(errorCode(mounted) == ErrorCode::InvalidArgument);
    }
    CHECK(mounts.size() == 2);
}

TEST_CASE("MountTable: mounting a scheme twice or to an empty directory fails", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    const Result<void> again = mounts.mount("Assets", "/elsewhere");
    CHECK(errorCode(again) == ErrorCode::AlreadyExists);
    CHECK_THAT(again.error().message, ContainsSubstring("/game/assets"));
    CHECK(mounts.directory("assets") == "/game/assets");

    CHECK(errorCode(mounts.mount("engine", "")) == ErrorCode::InvalidArgument);
}

TEST_CASE("MountTable: unmount() removes a scheme", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    CHECK(mounts.unmount("ASSETS"));
    CHECK_FALSE(mounts.unmount("assets"));
    CHECK(mounts.size() == 0);
    CHECK(errorCode(mounts.resolve("assets://hero.png")) == ErrorCode::NotFound);
    // The scheme can be mounted again, elsewhere.
    REQUIRE(mounts.mount("assets", "/mods/assets"));
    CHECK(mounts.resolve("assets://hero.png") == "/mods/assets/hero.png");
}

TEST_CASE("MountTable: paths that would leave their mount are rejected with an Error",
          "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    SECTION("'..' components") {
        for (const std::string_view path :
             {"assets://..", "assets://../save.dat", "assets://sprites/../../save.dat", "assets://sprites/..",
              "assets://sprites\\..\\..\\save.dat"}) {
            CAPTURE(path);
            const Result<std::string> resolved = mounts.resolve(path);
            CHECK(errorCode(resolved) == ErrorCode::InvalidArgument);
            CHECK_THAT(resolved.error().message, ContainsSubstring(std::string(path)));
            CHECK_THAT(resolved.error().message, ContainsSubstring("'..'"));
        }
    }
    SECTION("absolute paths and drive letters") {
        for (const std::string_view path :
             {"assets:///etc/passwd", "assets://\\Windows\\win.ini", "assets://C:/Windows/win.ini",
              "assets://C:secret.txt", "assets://hero.png:stream"}) {
            CAPTURE(path);
            CHECK(errorCode(mounts.resolve(path)) == ErrorCode::InvalidArgument);
        }
    }
    SECTION("'.' and empty components, so each file has one spelling") {
        for (const std::string_view path : {"assets://./hero.png", "assets://sprites/./hero.png",
                                            "assets://sprites//hero.png", "assets://sprites/", "assets://"}) {
            CAPTURE(path);
            CHECK(errorCode(mounts.resolve(path)) == ErrorCode::InvalidArgument);
        }
    }
    SECTION("no scheme or an invalid one") {
        for (const std::string_view path : {"hero.png", "/game/assets/hero.png", "C:/game/assets/hero.png",
                                            "://hero.png", "as sets://hero.png", "assets:/hero.png"}) {
            CAPTURE(path);
            CHECK(errorCode(mounts.resolve(path)) == ErrorCode::InvalidArgument);
        }
    }
    CHECK(files.reads().empty());
}

TEST_CASE("MountTable: a scheme without a mount is NotFound", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    const Result<std::string> resolved = mounts.resolve("engine://shaders/sprite.tshader");
    CHECK(errorCode(resolved) == ErrorCode::NotFound);
    CHECK_THAT(resolved.error().message, ContainsSubstring("engine://"));
}

TEST_CASE("MountTable: readFile() reads through the mount", "[assets][mount_table]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/assets/sprites/hero.png", "PNG");
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    const Result<std::vector<std::byte>> bytes = mounts.readFile("assets://sprites\\hero.png");
    REQUIRE(bytes.has_value());
    CHECK(*bytes == std::vector<std::byte>{std::byte{'P'}, std::byte{'N'}, std::byte{'G'}});
    CHECK(files.reads() == std::vector<std::string>{"/game/assets/sprites/hero.png"});
    CHECK(&mounts.fileSystem() == &files);

    SECTION("a missing file keeps the file system's error and names the virtual path") {
        const Result<std::vector<std::byte>> missing = mounts.readFile("assets://sprites/coin.png");
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().code == ErrorCode::NotFound);
        CHECK(missing.error().module == Module::Platform);
        CHECK_THAT(missing.error().message, ContainsSubstring("assets://sprites/coin.png"));
        CHECK_THAT(missing.error().message, ContainsSubstring("/game/assets/sprites/coin.png"));
    }
    SECTION("an invalid path is not read") {
        CHECK(errorCode(mounts.readFile("assets://../hero.png")) == ErrorCode::InvalidArgument);
        CHECK(files.reads().size() == 1);
    }
}

TEST_CASE("MountTable: openRead() opens a file through the mount for reads in parts",
          "[assets][mount_table]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/assets/music/cave.ogg", "OggS....");
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));

    Result<std::unique_ptr<platform::FileReader>> reader = mounts.openRead("assets://music/cave.ogg");
    REQUIRE(reader.has_value());
    CHECK((*reader)->size() == 8);
    std::vector<std::byte> part(2);
    REQUIRE((*reader)->read(1, part).has_value());
    CHECK(part == std::vector<std::byte>{std::byte{'g'}, std::byte{'g'}});
    CHECK(files.reads().empty()); // nothing was read whole

    const Result<std::unique_ptr<platform::FileReader>> missing = mounts.openRead("assets://music/day.ogg");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);
    CHECK_THAT(missing.error().message, ContainsSubstring("Cannot open 'assets://music/day.ogg'"));
    CHECK(errorCode(mounts.openRead("assets://../cave.ogg")) == ErrorCode::InvalidArgument);
}

TEST_CASE("Mount table: relative paths resolve against the file that names them", "[assets][mount]") {
    CHECK(resolveRelativePath("assets://maps/level.tmj", "../tiles/t.png") == "assets://tiles/t.png");
    CHECK(resolveRelativePath("assets://maps/level.tmj", "t.png") == "assets://maps/t.png");
    CHECK(resolveRelativePath("assets://maps/level.tmj", "./a/./b\\c.png") == "assets://maps/a/b/c.png");
    CHECK(resolveRelativePath("assets://level.tmj", "t.png") == "assets://t.png");
    CHECK(resolveRelativePath("assets://maps/level.tmj", "engine://fallback.png") == "engine://fallback.png");
    CHECK_FALSE(resolveRelativePath("assets://level.tmj", "../t.png").has_value());
}

TEST_CASE("Mount table: writes files through mounts", "[assets][mount]") {
    test::MemoryFileSystem files;
    files.addDirectory("/user/game");
    MountTable mounts{files};
    REQUIRE(mounts.mount("user", "/user/game"));
    const std::vector<std::byte> bytes{std::byte{'h'}, std::byte{'i'}};

    REQUIRE(mounts.writeFile("user://progress.json", bytes).has_value());
    CHECK(mounts.readFile("user://progress.json") == bytes);
    CHECK(files.exists("/user/game/progress.json"));

    SECTION("an invalid path is not written") {
        CHECK(errorCode(mounts.writeFile("user://../progress.json", bytes)) == ErrorCode::InvalidArgument);
    }
    SECTION("a scheme without a mount is NotFound") {
        CHECK(errorCode(mounts.writeFile("save://progress.json", bytes)) == ErrorCode::NotFound);
    }
}

TEST_CASE("MountTable: a pack is a source of its scheme", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"sprites/hero.png", "PNG"}, {"maps/level.tmj", "{}"}});
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));

    CHECK(mounts.isMounted("ASSETS"));
    CHECK(mounts.size() == 1);
    CHECK(mounts.readFile("assets://sprites/hero.png") == bytesOf("PNG"));
    CHECK(mounts.readFile("assets://maps\\level.tmj") == bytesOf("{}"));

    SECTION("a pack has no directory and no file system paths") {
        CHECK_FALSE(mounts.directory("assets").has_value());
        CHECK(errorCode(mounts.resolve("assets://sprites/hero.png")) == ErrorCode::NotFound);
    }
    SECTION("a pack cannot be written to") {
        const std::vector<std::byte> bytes = bytesOf("x");
        CHECK(errorCode(mounts.writeFile("assets://sprites/hero.png", bytes)) == ErrorCode::NotFound);
    }
    SECTION("a file the pack lacks is NotFound and names the virtual path") {
        const Result<std::vector<std::byte>> missing = mounts.readFile("assets://sprites/coin.png");
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().code == ErrorCode::NotFound);
        CHECK_THAT(missing.error().message, ContainsSubstring("assets://sprites/coin.png"));
    }
    SECTION("an entry's stamp is the pack's time and the entry's size") {
        const Result<platform::FileStamp> stamp = mounts.stamp("assets://sprites/hero.png");
        REQUIRE(stamp.has_value());
        CHECK(stamp->size == 3);
        CHECK(stamp->modified == files.stamp("/game/assets.tpak")->modified);

        // Rewriting the pack changes the stamp of its entries.
        addPack(files, "/game/assets.tpak", {{"sprites/hero.png", "PNG"}});
        CHECK(mounts.stamp("assets://sprites/hero.png")->modified != stamp->modified);
    }
    SECTION("a scheme is mounted once, and a pack that is not one fails") {
        CHECK(errorCode(mounts.mountPack("assets", "/game/assets.tpak")) == ErrorCode::AlreadyExists);
        CHECK(errorCode(mounts.mount("assets", "/game/assets")) == ErrorCode::AlreadyExists);
        files.addTextFile("/game/broken.tpak", "not a pack");
        CHECK(mounts.mountPack("broken", "/game/broken.tpak").error().code == ErrorCode::InvalidData);
        CHECK_FALSE(mounts.isMounted("broken"));
        CHECK(errorCode(mounts.mountPack("1bad", "/game/assets.tpak")) == ErrorCode::InvalidArgument);
    }
    SECTION("unmounting closes the pack's scheme") {
        CHECK(mounts.unmount("assets"));
        CHECK_FALSE(mounts.isMounted("assets"));
    }
}

TEST_CASE("MountTable: a pack that is replaced is read as it is now", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"hero.png", "old"}});
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));
    REQUIRE(mounts.readFile("assets://hero.png") == bytesOf("old"));
    const platform::FileStamp before = *mounts.stamp("assets://hero.png");

    addPack(files, "/game/assets.tpak", {{"hero.png", "newer"}, {"coin.png", "coin"}});

    const Result<platform::FileStamp> after = mounts.stamp("assets://hero.png");
    REQUIRE(after.has_value());
    CHECK(after->modified != before.modified);
    CHECK(after->size == 5);
    CHECK(mounts.readFile("assets://hero.png") == bytesOf("newer"));
    CHECK(mounts.readFile("assets://coin.png") == bytesOf("coin"));

    SECTION("openRead() opens the entry of the new pack") {
        addPack(files, "/game/assets.tpak", {{"hero.png", "newest"}});
        const Result<std::unique_ptr<platform::FileReader>> reader = mounts.openRead("assets://hero.png");
        REQUIRE(reader.has_value());
        CHECK((*reader)->size() == 6);
    }
    SECTION("a replacement that is not a pack fails until a pack is there again") {
        files.addTextFile("/game/assets.tpak", "half written");
        CHECK(errorCode(mounts.readFile("assets://hero.png")) == ErrorCode::InvalidData);
        CHECK(errorCode(mounts.stamp("assets://hero.png")) == ErrorCode::InvalidData);
        CHECK(errorCode(mounts.openRead("assets://hero.png")) == ErrorCode::InvalidData);

        addPack(files, "/game/assets.tpak", {{"hero.png", "fixed"}});
        CHECK(mounts.readFile("assets://hero.png") == bytesOf("fixed"));
        CHECK(errorCode(mounts.readFile("assets://coin.png")) == ErrorCode::NotFound);
    }
}

TEST_CASE("MountTable: a directory over a pack replaces and adds files", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"hero.png", "pack"}, {"coin.png", "pack"}});
    files.addTextFile("/game/mods/hero.png", "mod");
    files.addTextFile("/game/mods/hat.png", "mod");
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));
    REQUIRE(mounts.overlay("assets", "/game\\mods/"));

    CHECK(mounts.readFile("assets://hero.png") == bytesOf("mod"));
    CHECK(mounts.readFile("assets://hat.png") == bytesOf("mod"));
    CHECK(mounts.readFile("assets://coin.png") == bytesOf("pack"));
    CHECK(mounts.stamp("assets://hero.png")->size == 3);
    CHECK(mounts.stamp("assets://coin.png")->size == 4);
    CHECK(errorCode(mounts.readFile("assets://none.png")) == ErrorCode::NotFound);

    SECTION("the overlay is the directory that is resolved and written to") {
        CHECK(mounts.directory("assets") == "/game/mods");
        CHECK(mounts.resolve("assets://hero.png") == "/game/mods/hero.png");
        CHECK(mounts.resolve("assets://coin.png") == "/game/mods/coin.png");

        const std::vector<std::byte> bytes = bytesOf("new");
        REQUIRE(mounts.writeFile("assets://new.png", bytes));
        CHECK(files.exists("/game/mods/new.png"));
        CHECK(mounts.readFile("assets://new.png") == bytes);
    }
    SECTION("only a scheme that is mounted can be overlaid, with a directory") {
        CHECK(errorCode(mounts.overlay("engine", "/game/engine")) == ErrorCode::NotFound);
        CHECK(errorCode(mounts.overlay("assets", "")) == ErrorCode::InvalidArgument);
    }
    SECTION("a later directory is asked first") {
        files.addTextFile("/other/hero.png", "other");
        REQUIRE(mounts.overlay("assets", "/other"));
        CHECK(mounts.readFile("assets://hero.png") == bytesOf("other"));
        CHECK(mounts.readFile("assets://hat.png") == bytesOf("mod"));
    }
}

TEST_CASE("MountTable: openRead() opens the entries of a pack", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    const std::vector<std::byte> music = bytesOf("OggS....");
    const std::vector<std::byte> text = bytesOf(std::string(256, 'a'));
    const std::array inputs{PackInput{.path = "music/cave.ogg", .bytes = music, .compress = false},
                            PackInput{.path = "text/long.txt", .bytes = text, .compress = true}};
    const Result<std::vector<std::byte>> pack = writePack(inputs);
    REQUIRE(pack.has_value());
    files.addFile("/game/assets.tpak", *pack);
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));

    SECTION("a stored entry is read in ranges of the pack file") {
        Result<std::unique_ptr<platform::FileReader>> reader = mounts.openRead("assets://music/cave.ogg");
        REQUIRE(reader.has_value());
        CHECK((*reader)->size() == music.size());
        std::vector<std::byte> part(2);
        REQUIRE((*reader)->read(1, part).has_value());
        CHECK(part == std::vector<std::byte>{std::byte{'g'}, std::byte{'g'}});
        CHECK(files.reads().empty()); // nothing was read whole

        const Result<void> past = (*reader)->read(7, part);
        REQUIRE_FALSE(past.has_value());
        CHECK(past.error().code == ErrorCode::InvalidArgument);
        CHECK_THAT(past.error().message, ContainsSubstring("music/cave.ogg"));
    }
    SECTION("a compressed entry is read from memory") {
        Result<std::unique_ptr<platform::FileReader>> reader = mounts.openRead("assets://text/long.txt");
        REQUIRE(reader.has_value());
        CHECK((*reader)->size() == text.size());
        std::vector<std::byte> whole(text.size());
        REQUIRE((*reader)->read(0, whole).has_value());
        CHECK(whole == text);
    }
    SECTION("a directory over the pack is asked first") {
        files.addTextFile("/game/mods/music/cave.ogg", "mod");
        REQUIRE(mounts.overlay("assets", "/game/mods"));
        Result<std::unique_ptr<platform::FileReader>> reader = mounts.openRead("assets://music/cave.ogg");
        REQUIRE(reader.has_value());
        CHECK((*reader)->size() == 3);
    }
    SECTION("an entry the pack does not have is NotFound") {
        const Result<std::unique_ptr<platform::FileReader>> missing =
            mounts.openRead("assets://music/day.ogg");
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().code == ErrorCode::NotFound);
        CHECK_THAT(missing.error().message, ContainsSubstring("Cannot open 'assets://music/day.ogg'"));
    }
}

TEST_CASE("MountTable: a directory over a directory resolves to the one that has the file",
          "[assets][mount_table]") {
    test::MemoryFileSystem files;
    files.addTextFile("/base/a.txt", "base");
    files.addTextFile("/over/b.txt", "over");
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/base"));
    REQUIRE(mounts.overlay("assets", "/over"));

    CHECK(mounts.resolve("assets://a.txt") == "/base/a.txt");
    CHECK(mounts.resolve("assets://b.txt") == "/over/b.txt");
    CHECK(mounts.resolve("assets://c.txt") == "/over/c.txt");
    // A file only the first directory has is read from it.
    CHECK(mounts.readFile("assets://a.txt") == bytesOf("base"));
}

TEST_CASE("MountTable: a table moves with its sources", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"hero.png", "pack"}});
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));

    MountTable moved{std::move(mounts)};
    CHECK(moved.readFile("assets://hero.png") == bytesOf("pack"));

    std::optional<MountTable> held;
    held.emplace(std::move(moved));
    CHECK(held->readFile("assets://hero.png") == bytesOf("pack"));
}
