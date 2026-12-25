// The edits every editor offers (#1021): each one undone and redone gives the same scene files as before, the
// selection follows, a delete gives the camera its door back, and pasting works across documents.

#include <teserra/editor/edits.hpp>

#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::redo;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::undo;

namespace {

// Undoes the newest edit and checks the file is `before`, then redoes it and checks the file is `after`.
void checkUndoRedo(RoomDocument& room, const std::string& before, const std::string& after) {
    REQUIRE(undo(room.document));
    CHECK(room.file() == before);
    REQUIRE(redo(room.document));
    CHECK(room.file() == after);
}

} // namespace

TEST_CASE("createEntity: a named entity, selected, below a parent if one is given", "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity room10 = room.at(0x10);
    const Result<ecs::Entity> chair = createEntity(room.document, "Chair", room10);
    REQUIRE(chair.has_value());
    ecs::World& world = room.document.world();
    CHECK(world.get<scene::Name>(*chair).value == "Chair");
    CHECK(world.get<scene::Parent>(*chair).entity == room10);
    const u64 id = room.document.idOf(*chair);
    CHECK(room.document.isSelected(id));
    CHECK(room.document.undoLabel() == "Create entity");
    checkUndoRedo(room, original, room.file());

    REQUIRE(undo(room.document));
    CHECK(room.document.selection().empty());
    const scene::Children& children = world.get<scene::Children>(room10);
    CHECK(children.entities.size() == 3); // the door, the crate and the lamp: the chair is gone from it
}

TEST_CASE("deleteEntities: the trees go, and undoing points the camera at the door again",
          "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity door = room.at(0x11);
    const ecs::Entity camera = room.at(0x13);
    const std::array selected{door};
    room.document.select(selected);

    REQUIRE(deleteEntities(room.document, selected).has_value());
    CHECK(room.document.entity(0x11) == ecs::Entity{});
    CHECK(room.document.entity(0x12) == ecs::Entity{}); // the handle below it too
    CHECK(room.document.selection().empty());
    CHECK(room.document.undoLabel() == "Delete 2 entities");
    const std::string deleted = room.file();

    REQUIRE(undo(room.document));
    CHECK(room.file() == original);
    const ecs::Entity restored = room.document.entity(0x11);
    REQUIRE(room.document.world().isAlive(restored));
    CHECK(room.document.world().get<scene::CameraFollow>(camera).target == restored);
    CHECK(room.document.isSelected(0x11));
    REQUIRE(redo(room.document));
    CHECK(room.file() == deleted);

    CHECK(deleteEntities(room.document, {}).has_value());
    CHECK(room.document.history().size() == 1); // deleting nothing is no edit
}

TEST_CASE("copyEntities and pasteEntities: copies with ids of their own, in another document too",
          "[editor][edits]") {
    RoomDocument room;
    const ecs::Entity door = room.at(0x11);
    const std::array copied{door};
    const Result<std::string> clipboard = copyEntities(room.document, copied);
    REQUIRE(clipboard.has_value());
    CHECK_FALSE(room.document.canUndo()); // a copy is no edit

    RoomDocument other;
    other.document.clear();
    const std::string empty = other.file();
    const Result<std::vector<ecs::Entity>> pasted = pasteEntities(other.document, *clipboard);
    REQUIRE(pasted.has_value());
    REQUIRE(pasted->size() == 2); // the door and its handle
    ecs::World& world = other.document.world();
    CHECK(world.get<scene::Name>((*pasted)[0]).value == "Door");
    CHECK(world.get<scene::Parent>((*pasted)[1]).entity == (*pasted)[0]);
    CHECK_FALSE(world.has<scene::Parent>((*pasted)[0])); // the room is not in this document
    CHECK(other.document.selection().size() == 1);
    CHECK(other.document.isSelected(other.document.idOf((*pasted)[0])));
    checkUndoRedo(other, empty, other.file());

    CHECK_FALSE(pasteEntities(other.document, "not a scene").has_value());
    CHECK(other.document.history().size() == 1);
}

TEST_CASE("duplicateEntities: copies next to the originals, selected", "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity room10 = room.at(0x10);
    const ecs::Entity crate = room.at(0x14);
    const std::array duplicated{crate};
    const Result<std::vector<ecs::Entity>> copies = duplicateEntities(room.document, duplicated);
    REQUIRE(copies.has_value());
    REQUIRE(copies->size() == 1);
    ecs::World& world = room.document.world();
    CHECK(world.get<scene::Parent>(copies->front()).entity == room10);
    CHECK(world.get<scene::Collider>(copies->front()).size == world.get<scene::Collider>(crate).size);
    CHECK(room.document.idOf(copies->front()) != 0x14);
    CHECK(room.document.isSelected(room.document.idOf(copies->front())));
    checkUndoRedo(room, original, room.file());
}

TEST_CASE("setParent: moves entities in the hierarchy, and refuses a loop", "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity room10 = room.at(0x10);
    const ecs::Entity door = room.at(0x11);
    const ecs::Entity crate = room.at(0x14);
    const std::array moved{crate};
    REQUIRE(setParent(room.document, moved, door).has_value());
    ecs::World& world = room.document.world();
    CHECK(world.get<scene::Parent>(crate).entity == door);
    checkUndoRedo(room, original, room.file());

    REQUIRE(undo(room.document));
    CHECK(world.get<scene::Parent>(crate).entity == room10);
    REQUIRE(setParent(room.document, moved, ecs::Entity{}).has_value());
    CHECK_FALSE(world.has<scene::Parent>(crate));
    CHECK(room.document.undoLabel() == "Clear parent");

    const std::array roots{room10};
    const ecs::Entity handle = room.at(0x12);
    const usize edits = room.document.history().size();
    CHECK_FALSE(setParent(room.document, roots, handle).has_value());
    CHECK_FALSE(setParent(room.document, roots, room10).has_value());
    CHECK(room.document.history().size() == edits);
}

TEST_CASE("rename: sets the name, or takes it off", "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity lamp = room.at(0x15);
    REQUIRE(rename(room.document, lamp, "Lantern").has_value());
    CHECK(room.document.world().get<scene::Name>(lamp).value == "Lantern");
    checkUndoRedo(room, original, room.file());
    REQUIRE(rename(room.document, lamp, "").has_value());
    CHECK_FALSE(room.document.world().has<scene::Name>(lamp));
    REQUIRE(undo(room.document));
    CHECK(room.document.world().get<scene::Name>(lamp).value == "Lantern");
}

TEST_CASE("addComponent and removeComponent: by the schema's names", "[editor][edits]") {
    RoomDocument room;
    const std::string original = room.file();
    const ecs::Entity lamp = room.at(0x15);
    REQUIRE(addComponent(room.document, lamp, "Collider").has_value());
    CHECK(room.document.world().has<scene::Collider>(lamp));
    CHECK(room.document.undoLabel() == "Add Collider");
    checkUndoRedo(room, original, room.file());
    REQUIRE(addComponent(room.document, lamp, "Collider").has_value());
    CHECK(room.document.history().size() == 1); // it has one already

    REQUIRE(removeComponent(room.document, lamp, "Collider").has_value());
    CHECK_FALSE(room.document.world().has<scene::Collider>(lamp));
    CHECK(room.document.undoLabel() == "Remove Collider");
    REQUIRE(undo(room.document));
    CHECK(room.document.world().has<scene::Collider>(lamp));
    CHECK(room.file().find("FutureGlow") != std::string::npos); // what the schema does not know stays

    const Result<void> unknown = addComponent(room.document, lamp, "Wobble");
    REQUIRE_FALSE(unknown.has_value());
    CHECK(unknown.error().code == ErrorCode::NotFound);
    CHECK_FALSE(removeComponent(room.document, lamp, "Wobble").has_value());
}
