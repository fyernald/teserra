// Editor documents (#1021): opening and saving a scene, whether it is modified, any change undone and redone
// to the same file, gestures as one step, failed edits left out, and a selection kept by stable ids.

#include <teserra/editor/document.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::redo;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::undo;

namespace {

// An edit that moves `entity` right by `step`.
Result<void> moveRight(Document& document, ecs::Entity entity, f32 step, u64 mergeKey = 0) {
    const std::array touched{entity};
    return document.change(
        "Move", touched,
        [&](ecs::World& world) -> Result<void> {
            world.get<scene::Transform>(entity).position.x += step;
            return {};
        },
        ChangeOptions{.mergeKey = mergeKey});
}

} // namespace

TEST_CASE("Document: an opened scene saves as it was read, and is not modified", "[editor][document]") {
    RoomDocument room;
    CHECK(room.document.path() == "assets://levels/room.tscene");
    CHECK_FALSE(room.document.modified());
    CHECK_FALSE(room.document.canUndo());
    const std::string file = room.file();
    CHECK(file.find(R"("value": "Lamp")") != std::string::npos);
    CHECK(file.find("FutureGlow") != std::string::npos); // what the build does not know stays

    scene::Scene other("Other");
    Document again(other, room.schema);
    REQUIRE(again.open(file, "copy.tscene").has_value());
    const Result<std::string> reread = again.save();
    REQUIRE(reread.has_value());
    CHECK(*reread == file);
}

TEST_CASE("Document: a scene that cannot be read leaves an empty document", "[editor][document]") {
    RoomDocument room;
    CHECK_FALSE(room.document.open("{ not json", "broken.tscene").has_value());
    CHECK(room.document.path() == "broken.tscene");
    CHECK(room.document.entity(0x10) == ecs::Entity{});
    CHECK_FALSE(room.document.canUndo());

    room.document.clear();
    CHECK(room.document.path().empty());
    CHECK_FALSE(room.document.modified());
}

TEST_CASE("Document: a change undoes and redoes to the same files", "[editor][document]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity door = room.at(0x11);
    REQUIRE(moveRight(room.document, door, 3.0F).has_value());
    const std::string moved = room.file();
    CHECK(moved != original);
    CHECK(room.document.modified());
    CHECK(room.document.undoLabel() == "Move");
    CHECK(room.document.redoLabel().empty());

    REQUIRE(undo(room.document));
    CHECK(room.file() == original);
    CHECK_FALSE(room.document.modified());
    CHECK(room.document.redoLabel() == "Move");
    CHECK(room.document.world().isAlive(door)); // read back onto the same entity: handles stay valid

    REQUIRE(redo(room.document));
    CHECK(room.file() == moved);
    CHECK(undo(room.document));
    CHECK_FALSE(undo(room.document));
}

TEST_CASE("Document: saving marks the state, and undoing past it modifies again", "[editor][document]") {
    RoomDocument room;
    const ecs::Entity crate = room.at(0x14);
    REQUIRE(moveRight(room.document, crate, 1.0F).has_value());
    room.document.markSaved();
    CHECK_FALSE(room.document.modified());
    REQUIRE(undo(room.document));
    CHECK(room.document.modified());
    REQUIRE(redo(room.document));
    CHECK_FALSE(room.document.modified());
}

TEST_CASE("Document: the steps of a drag are one edit until the gesture closes", "[editor][document]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity crate = room.at(0x14);
    for (int step = 0; step < 5; ++step) {
        REQUIRE(moveRight(room.document, crate, 0.5F, 42).has_value());
    }
    CHECK(room.document.history().size() == 1);
    CHECK(room.document.world().get<scene::Transform>(crate).position.x == 6.5F);

    room.document.closeGesture();
    REQUIRE(moveRight(room.document, crate, 0.5F, 42).has_value());
    CHECK(room.document.history().size() == 2);

    REQUIRE(undo(room.document));
    CHECK(room.document.world().get<scene::Transform>(crate).position.x == 6.5F);
    REQUIRE(undo(room.document));
    CHECK(room.file() == original);
}

TEST_CASE("Document: an edit that fails is not recorded", "[editor][document]") {
    RoomDocument room;
    const ecs::Entity door = room.at(0x11);
    const std::array touched{door};
    const Result<void> changed = room.document.change("Nothing", touched, [](ecs::World&) -> Result<void> {
        return fail(ErrorCode::InvalidArgument, Module::Editor, "Not today");
    });
    CHECK_FALSE(changed.has_value());
    CHECK_FALSE(room.document.canUndo());
    CHECK_FALSE(room.document.modified());
}

TEST_CASE("Document: an edit may make entities, which undo destroys and redo makes with their ids",
          "[editor][document]") {
    RoomDocument room;
    const std::string original = room.file();
    ecs::Entity made{};
    REQUIRE(room.document
                .change(
                    "Spawn", {},
                    [&](ecs::World& world) -> Result<void> {
                        made = world.create();
                        world.add<scene::Name>(made, scene::Name{.value = "Spark"});
                        return {};
                    },
                    ChangeOptions{.select = SelectAfter::Made})
                .has_value());
    const u64 id = room.document.idOf(made);
    CHECK(id == 0x100);
    CHECK(room.document.selection().size() == 1);
    CHECK(room.document.isSelected(id));
    const std::string spawned = room.file();

    REQUIRE(undo(room.document));
    CHECK_FALSE(room.document.world().isAlive(made));
    CHECK(room.document.selection().empty());
    CHECK(room.file() == original);

    REQUIRE(redo(room.document));
    CHECK(room.document.entity(id) != ecs::Entity{});
    CHECK(room.document.isSelected(id));
    CHECK(room.file() == spawned);
}

TEST_CASE("Document: the selection is kept by stable ids, across undo and redo", "[editor][document]") {
    RoomDocument room;
    const ecs::Entity door = room.at(0x11);
    const ecs::Entity crate = room.at(0x14);
    const std::array picked{crate, door, crate, ecs::Entity{}};
    room.document.select(picked);
    CHECK(std::vector<u64>(room.document.selection().begin(), room.document.selection().end()) ==
          std::vector<u64>{0x14, 0x11});
    CHECK(room.document.selectedEntities() == std::vector<ecs::Entity>{crate, door});

    const std::array touched{crate};
    REQUIRE(room.document
                .change("Remove crate", touched,
                        [&](ecs::World& world) -> Result<void> {
                            world.destroy(crate);
                            return {};
                        })
                .has_value());
    CHECK(std::vector<u64>(room.document.selection().begin(), room.document.selection().end()) ==
          std::vector<u64>{0x11}); // what an edit destroys is no longer selected

    REQUIRE(undo(room.document));
    CHECK(room.document.isSelected(0x14));
    const std::vector<ecs::Entity> selected = room.document.selectedEntities();
    REQUIRE(selected.size() == 2);
    CHECK(room.document.idOf(selected[0]) == 0x14); // the crate made again, with its id
    CHECK(room.document.idOf(selected[1]) == 0x11);
}

TEST_CASE("Document: an edit of a project's file undoes and redoes the file, and merges in its gesture",
          "[editor][document]") {
    teserra::test::MemoryFileSystem files{"/game"};
    files.addTextFile("/game/assets/door.tclip", "one");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    scene::Scene edited{"Edited"};
    const scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document(edited, schema, {.files = &mounts});
    const auto text = [&] {
        const Result<std::vector<std::byte>> bytes = mounts.readFile("assets://door.tclip");
        REQUIRE(bytes.has_value());
        return std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size()); // NOLINT
    };

    REQUIRE(document.changeFile("Key", "assets://door.tclip", "two").has_value());
    CHECK(text() == "two");
    CHECK(document.history().size() == 1);
    CHECK(document.undoLabel() == "Key");
    REQUIRE(document.changeFile("Same", "assets://door.tclip", "two").has_value()); // no change, no edit
    CHECK(document.history().size() == 1);

    // A drag: one step, then an entity edit with the same key is a step of its own.
    REQUIRE(document.changeFile("Move key", "assets://door.tclip", "three", 7).has_value());
    REQUIRE(document.changeFile("Move key", "assets://door.tclip", "four", 7).has_value());
    CHECK(document.history().size() == 2);
    REQUIRE(document
                .change(
                    "Make", {},
                    [](ecs::World& world) -> Result<void> {
                        static_cast<void>(world.create());
                        return {};
                    },
                    ChangeOptions{.mergeKey = 7})
                .has_value());
    CHECK(document.history().size() == 3);
    document.closeGesture();

    CHECK(undo(document));
    CHECK(undo(document));
    CHECK(text() == "two");
    CHECK(undo(document));
    CHECK(text() == "one");
    CHECK(redo(document));
    CHECK(text() == "two");

    // A file that does not exist is not made by an edit, and a document without files edits none.
    CHECK_FALSE(document.changeFile("New", "assets://missing.tclip", "x").has_value());
    Document without(edited, schema);
    CHECK_FALSE(without.changeFile("Key", "assets://door.tclip", "five").has_value());
}
