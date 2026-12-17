// MountTable: schemes, resolving virtual paths, rejecting paths that would leave their mount, reading files
// through mounts, and mounts of several sources: packs and directories over them.

#include <teserra/assets/mount_table.hpp>

#include <teserra/assets/pack_file.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <initializer_list>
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

// The bytes of `text`.
std::vector<std::byte> bytesOf(std::string_view text) {
    std::vector<std::byte> bytes(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        bytes[index] = static_cast<std::byte>(text[index]);
    }
    return bytes;
}

// Writes a pack of the given `{path, text}` files to `packPath`.
void addPack(test::MemoryFileSystem& files, const std::string& packPath,
             std::initializer_list<std::array<std::string_view, 2>> entries) {
    std::vector<std::vector<std::byte>> contents;
    contents.reserve(entries.size());
    std::vector<PackInput> inputs;
    for (const auto& [path, text] : entries) {
        inputs.push_back(PackInput{.path = std::string(path), .bytes = contents.emplace_back(bytesOf(text))});
    }
    Result<std::vector<std::byte>> pack = writePack(inputs);
    REQUIRE(pack.has_value());
    files.addFile(packPath, std::move(*pack));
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

TEST_CASE("MountTable: a mounted pack is read like a directory", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"sprites/hero.png", "PNG"}, {"maps/level.tmj", "{}"}});
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("Assets", "/game/assets.tpak"));

    CHECK(mounts.isMounted("assets"));
    CHECK(mounts.readFile("assets://sprites/hero.png") == bytesOf("PNG"));
    CHECK(mounts.readFile("ASSETS://maps\\level.tmj") == bytesOf("{}"));
    // The pack was read when it was opened; reading its entries asks the file system for nothing more.
    CHECK(files.reads().empty());

    SECTION("an entry's stamp is the pack's time with the entry's size") {
        const Result<platform::FileStamp> pack = files.stamp("/game/assets.tpak");
        REQUIRE(pack.has_value());
        CHECK(mounts.stamp("assets://sprites/hero.png") ==
              platform::FileStamp{.modified = pack->modified, .size = 3});
        // A rewritten pack has a later time, so hot reload sees its entries as changed.
        addPack(files, "/game/assets.tpak", {{"sprites/hero.png", "PNG"}});
        const Result<platform::FileStamp> after = mounts.stamp("assets://sprites/hero.png");
        REQUIRE(after.has_value());
        CHECK(after->modified > pack->modified);
    }
    SECTION("a missing entry is NotFound and names the virtual path") {
        const Result<std::vector<std::byte>> missing = mounts.readFile("assets://sprites/coin.png");
        CHECK(errorCode(missing) == ErrorCode::NotFound);
        CHECK_THAT(missing.error().message, ContainsSubstring("assets://sprites/coin.png"));
        CHECK(errorCode(mounts.stamp("assets://sprites/coin.png")) == ErrorCode::NotFound);
    }
    SECTION("a pack has no file system paths and is never written") {
        CHECK_FALSE(mounts.directory("assets").has_value());
        CHECK(errorCode(mounts.resolve("assets://sprites/hero.png")) == ErrorCode::Unsupported);
        const Result<void> written = mounts.writeFile("assets://save.json", bytesOf("{}"));
        CHECK(errorCode(written) == ErrorCode::Unsupported);
        CHECK_THAT(written.error().message, ContainsSubstring("assets://save.json"));
        CHECK_FALSE(files.exists("/game/save.json"));
    }
    SECTION("an invalid path is rejected before any source is asked") {
        CHECK(errorCode(mounts.readFile("assets://../hero.png")) == ErrorCode::InvalidArgument);
        CHECK(errorCode(mounts.stamp("assets://sprites//hero.png")) == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("MountTable: mounting a pack that cannot be read mounts nothing", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/notes.txt", "not a pack");
    MountTable mounts{files};

    const Result<void> missing = mounts.mountPack("assets", "/game/missing.tpak");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);
    CHECK(errorCode(mounts.mountPack("assets", "/game/notes.txt")) == ErrorCode::InvalidData);
    CHECK(errorCode(mounts.mountPack("as sets", "/game/notes.txt")) == ErrorCode::InvalidArgument);
    CHECK_FALSE(mounts.isMounted("assets"));
    CHECK(mounts.size() == 0);

    SECTION("a mounted scheme is not mounted to a pack again") {
        addPack(files, "/game/assets.tpak", {{"hero.png", "PNG"}});
        REQUIRE(mounts.mount("assets", "/game/assets"));
        const Result<void> again = mounts.mountPack("assets", "/game/assets.tpak");
        CHECK(errorCode(again) == ErrorCode::AlreadyExists);
        CHECK_THAT(again.error().message, ContainsSubstring("/game/assets"));
    }
}

TEST_CASE("MountTable: sources mounted over others are read first", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    addPack(files, "/game/assets.tpak", {{"hero.png", "packed hero"}, {"coin.png", "packed coin"}});
    files.addTextFile("/game/mods/hero.png", "modded hero");
    files.addTextFile("/game/mods/maps/new.tmj", "new map");
    MountTable mounts{files};
    REQUIRE(mounts.mountPack("assets", "/game/assets.tpak"));
    REQUIRE(mounts.mountOver("assets", "/game/mods/"));

    // A file of the mods replaces the pack's, a new path adds one, and the rest comes from the pack.
    CHECK(mounts.readFile("assets://hero.png") == bytesOf("modded hero"));
    CHECK(mounts.readFile("assets://maps/new.tmj") == bytesOf("new map"));
    CHECK(mounts.readFile("assets://coin.png") == bytesOf("packed coin"));
    CHECK(mounts.stamp("assets://hero.png") == files.stamp("/game/mods/hero.png"));
    CHECK(mounts.size() == 1);

    SECTION("writes go to the last mounted directory") {
        CHECK(mounts.directory("assets") == "/game/mods");
        CHECK(mounts.resolve("assets://coin.png") == "/game/mods/coin.png");
        REQUIRE(mounts.writeFile("assets://coin.png", bytesOf("saved coin")));
        CHECK(mounts.readFile("assets://coin.png") == bytesOf("saved coin"));
    }
    SECTION("a file in no source is NotFound") {
        const Result<std::vector<std::byte>> missing = mounts.readFile("assets://gem.png");
        CHECK(errorCode(missing) == ErrorCode::NotFound);
        CHECK_THAT(missing.error().message, ContainsSubstring("assets://gem.png"));
    }
    SECTION("a pack over them is read before both") {
        addPack(files, "/game/patch.tpak", {{"hero.png", "patched hero"}});
        REQUIRE(mounts.mountPackOver("assets", "/game/patch.tpak"));
        CHECK(mounts.readFile("assets://hero.png") == bytesOf("patched hero"));
        CHECK(mounts.readFile("assets://coin.png") == bytesOf("packed coin"));
        // The mods are still where writes go.
        CHECK(mounts.directory("assets") == "/game/mods");
    }
    SECTION("unmount() removes every source") {
        CHECK(mounts.unmount("assets"));
        CHECK_FALSE(mounts.isMounted("assets"));
        CHECK(errorCode(mounts.readFile("assets://hero.png")) == ErrorCode::NotFound);
    }
}

TEST_CASE("MountTable: mounting over a scheme that is not mounted mounts it", "[assets][mount_table][pack]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/assets/hero.png", "hero");
    addPack(files, "/game/engine.tpak", {{"fonts/default.tfont", "font"}});
    MountTable mounts{files};

    REQUIRE(mounts.mountOver("assets", "/game/assets"));
    REQUIRE(mounts.mountPackOver("engine", "/game/engine.tpak"));
    CHECK(mounts.readFile("assets://hero.png") == bytesOf("hero"));
    CHECK(mounts.readFile("engine://fonts/default.tfont") == bytesOf("font"));
    CHECK(mounts.size() == 2);

    SECTION("a directory over a directory") {
        files.addTextFile("/game/overrides/hero.png", "override");
        REQUIRE(mounts.mountOver("assets", "/game/overrides"));
        CHECK(mounts.readFile("assets://hero.png") == bytesOf("override"));
        // The first directory is read last, so a file in no directory keeps the file system's error.
        const Result<std::vector<std::byte>> missing = mounts.readFile("assets://gem.png");
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().module == Module::Platform);
        CHECK_THAT(missing.error().message, ContainsSubstring("/game/assets/gem.png"));
    }
    SECTION("invalid schemes and empty directories are rejected") {
        CHECK(errorCode(mounts.mountOver("2d", "/game/assets")) == ErrorCode::InvalidArgument);
        CHECK(errorCode(mounts.mountOver("assets", "")) == ErrorCode::InvalidArgument);
        CHECK(errorCode(mounts.mountPackOver("", "/game/engine.tpak")) == ErrorCode::InvalidArgument);
    }
}
