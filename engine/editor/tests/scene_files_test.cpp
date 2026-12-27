// The files of a document (#1022): a scene built from nothing, saved, closed and opened again; Save As; and
// the autosave that keeps the last minute of unsaved work and offers it back after a crash.

#include <teserra/editor/scene_files.hpp>

#include <teserra/editor/edits.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::kRoom;
using teserra::editor::test::RoomDocument;

namespace {

std::string textOf(teserra::test::MemoryFileSystem& files, const std::string& path) {
    const Result<std::vector<std::byte>> bytes = files.readFile(path);
    REQUIRE(bytes.has_value());
    std::string text;
    for (const std::byte byte : *bytes) {
        text.push_back(static_cast<char>(byte));
    }
    return text;
}

constexpr const char* kUntitled = "/user/untitled.tscene.autosave";

} // namespace

TEST_CASE("autosavePath: next to the file, or the untitled path", "[editor][files]") {
    const AutosaveOptions options{.untitledPath = kUntitled};
    CHECK(autosavePath("/game/levels/cave.tscene", options) == "/game/levels/cave.tscene.autosave");
    CHECK(autosavePath("", options) == kUntitled);
    CHECK(autosavePath("", {}).empty());
}

TEST_CASE("SceneFiles: a scene built from nothing is saved, closed and opened again", "[editor][files]") {
    RoomDocument room;
    teserra::test::MemoryFileSystem disk;
    disk.addDirectory("/game/levels");
    SceneFiles files(room.document, disk);

    files.newScene();
    CHECK(room.document.path().empty());
    CHECK(files.save().error().code == ErrorCode::InvalidArgument); // no file yet
    const Result<ecs::Entity> made = createEntity(room.document, "Tree");
    REQUIRE(made.has_value());
    REQUIRE(room.document.modified());
    REQUIRE(files.saveAs("/game/levels/forest.tscene").has_value());
    CHECK(room.document.path() == "/game/levels/forest.tscene");
    CHECK_FALSE(room.document.modified());
    const std::string saved = textOf(disk, "/game/levels/forest.tscene");
    CHECK(saved.find("Tree") != std::string::npos);

    files.newScene();
    REQUIRE(files.open("/game/levels/forest.tscene").has_value());
    CHECK(room.file() == saved);
    CHECK_FALSE(room.document.modified());
    CHECK_FALSE(room.document.canUndo());

    // A file that is not there leaves an empty document with that path, to save as a new file.
    CHECK(files.open("/game/levels/missing.tscene").error().code == ErrorCode::NotFound);
    CHECK(room.document.path() == "/game/levels/missing.tscene");
}

TEST_CASE("SceneFiles: the autosave keeps unsaved work once a minute, next to the file", "[editor][files]") {
    RoomDocument room;
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", kRoom);
    SceneFiles files(room.document, disk, {.intervalSeconds = 60.0});
    REQUIRE(files.open("/game/room.tscene").has_value());
    const std::string autosave = "/game/room.tscene.autosave";

    // Nothing to keep while the scene is as saved.
    CHECK(files.autosave(120.0) == Result<bool>(false));
    CHECK_FALSE(disk.exists(autosave));

    REQUIRE(rename(room.document, room.at(0x14), "Barrel").has_value());
    CHECK(files.autosave(59.0) == Result<bool>(true)); // the minute had already passed
    CHECK(textOf(disk, autosave).find("Barrel") != std::string::npos);
    CHECK(files.autosaveNow() == Result<bool>(false)); // nothing new since
    REQUIRE(rename(room.document, room.at(0x14), "Box").has_value());
    CHECK(files.autosave(30.0) == Result<bool>(false)); // not a minute since the last one
    CHECK(files.autosave(30.0) == Result<bool>(true));
    CHECK(textOf(disk, "/game/room.tscene").find("Box") == std::string::npos); // the file is left alone
    CHECK(files.hasRecovery("/game/room.tscene"));

    // Saving makes the autosave pointless.
    REQUIRE(files.save().has_value());
    CHECK_FALSE(disk.exists(autosave));
    CHECK_FALSE(files.hasRecovery("/game/room.tscene"));
}

TEST_CASE("SceneFiles: after a crash the autosave is offered back, and stays unsaved", "[editor][files]") {
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", kRoom);
    {
        RoomDocument before;
        SceneFiles files(before.document, disk);
        REQUIRE(files.open("/game/room.tscene").has_value());
        REQUIRE(rename(before.document, before.at(0x11), "Gate").has_value());
        REQUIRE(files.autosaveNow() == Result<bool>(true));
        // The editor stops here without saving.
    }
    RoomDocument after;
    SceneFiles files(after.document, disk);
    REQUIRE(files.hasRecovery("/game/room.tscene"));
    REQUIRE(files.recover("/game/room.tscene").has_value());
    CHECK(after.file().find("Gate") != std::string::npos);
    CHECK(after.document.path() == "/game/room.tscene");
    CHECK(after.document.modified());
    CHECK(files.autosaveNow() == Result<bool>(false)); // the autosave holds this already

    // Throwing the work away removes it; the saved file is what opens.
    files.discardRecovery("/game/room.tscene");
    CHECK_FALSE(files.hasRecovery("/game/room.tscene"));
    REQUIRE(files.open("/game/room.tscene").has_value());
    CHECK(after.file().find("Gate") == std::string::npos);

    // An autosave older than its file was saved over: there is nothing to recover.
    disk.addTextFile("/game/room.tscene.autosave", kRoom);
    disk.addTextFile("/game/room.tscene", kRoom);
    CHECK_FALSE(files.hasRecovery("/game/room.tscene"));
}

TEST_CASE("SceneFiles: a scene without a file is autosaved to the untitled path", "[editor][files]") {
    RoomDocument room;
    teserra::test::MemoryFileSystem disk;
    disk.addDirectory("/user");
    disk.addDirectory("/game");
    SceneFiles files(room.document, disk, {.untitledPath = kUntitled});
    files.newScene();
    REQUIRE(createEntity(room.document, "Sketch").has_value());
    REQUIRE(files.autosaveNow() == Result<bool>(true));
    CHECK(files.hasRecovery({}));

    // Saved as a file, the work is there and the untitled autosave goes.
    REQUIRE(files.saveAs("/game/sketch.tscene").has_value());
    CHECK_FALSE(disk.exists(kUntitled));

    // Without an untitled path a new scene is not autosaved.
    SceneFiles plain(room.document, disk);
    plain.newScene();
    REQUIRE(createEntity(room.document, "Lost").has_value());
    CHECK(plain.autosaveNow() == Result<bool>(false));
}
