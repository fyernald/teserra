// The rows of the outliner (#1022): the tree in the order of the scene, names and kinds, a search that keeps
// the parents that lead to what matches, and closed parents; and the panel used with the mouse.

#include <teserra/editor/panels/outliner.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/transform.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::WindowFrames;

namespace {

// "name:depth" of each row, with a * on a row shown only for what is below it.
std::vector<std::string> describe(const std::vector<OutlinerRow>& rows) {
    std::vector<std::string> text;
    text.reserve(rows.size());
    for (const OutlinerRow& row : rows) {
        text.push_back(row.name + ":" + std::to_string(row.depth) + (row.context ? "*" : ""));
    }
    return text;
}

} // namespace

TEST_CASE("Outliner: the tree of the scene, parents before their children", "[editor][outliner]") {
    RoomDocument room;
    const std::vector<OutlinerRow> rows = outlinerRows(room.document);
    CHECK(describe(rows) ==
          std::vector<std::string>{"Room:0", "Door:1", "Handle:2", "Crate:1", "Lamp:1", "Camera:0"});
    REQUIRE(rows.size() == 6);
    CHECK(rows[0].hasChildren);
    CHECK_FALSE(rows[2].hasChildren);
    CHECK(rows[0].id == 0x10);
    CHECK(rows[0].entity == room.at(0x10));
}

TEST_CASE("Outliner: the kind of an entity comes from its components", "[editor][outliner]") {
    RoomDocument room;
    const std::vector<OutlinerRow> rows = outlinerRows(room.document);
    REQUIRE(rows.size() == 6);
    CHECK(rows[0].kind == "Entity");       // a room with a Transform only
    CHECK(rows[2].kind == "Collider");     // the handle
    CHECK(rows[5].kind == "CameraFollow"); // the first component that is not a common one
    const Result<ecs::Entity> made = createEntity(room.document, "");
    REQUIRE(made.has_value());
    CHECK(outlinerRows(room.document).back().name == "Entity 100"); // no name: its id
}

TEST_CASE("Outliner: a search keeps the parents of what matches, whatever the case", "[editor][outliner]") {
    RoomDocument room;
    CHECK(describe(outlinerRows(room.document, "hAnD")) ==
          std::vector<std::string>{"Room:0*", "Door:1*", "Handle:2"});
    CHECK(describe(outlinerRows(room.document, "collider")) ==
          std::vector<std::string>{"Room:0*", "Door:1*", "Handle:2", "Crate:1"});
    CHECK(outlinerRows(room.document, "nothing like it").empty());
    // A matching parent shows its children only where they match too.
    CHECK(describe(outlinerRows(room.document, "oo")) == std::vector<std::string>{"Room:0", "Door:1"});
}

TEST_CASE("Outliner: a closed parent hides what is below it, but not from a search", "[editor][outliner]") {
    RoomDocument room;
    const std::unordered_set<u64> closed{0x11};
    CHECK(describe(outlinerRows(room.document, {}, closed)) ==
          std::vector<std::string>{"Room:0", "Door:1", "Crate:1", "Lamp:1", "Camera:0"});
    CHECK(describe(outlinerRows(room.document, "handle", closed)) ==
          std::vector<std::string>{"Room:0*", "Door:1*", "Handle:2"});
}

namespace {

// The editor's window with the standard panels over the room, and its outliner.
struct OutlinerWindow {
    OutlinerWindow() {
        addStandardActions(window, room.document);
        addStandardPanels(window);
        frames.build(window, room.document);
        outliner = dynamic_cast<OutlinerPanel*>(window.findPanel("Outliner"));
        REQUIRE(outliner != nullptr);
    }
    ecs::Entity row(u64 id) { return outliner->rowEntity(id); }
    bool parentIs(u64 child, u64 parent) {
        const scene::Parent* link = room.document.world().tryGet<scene::Parent>(room.at(child));
        return parent == 0 ? link == nullptr || link->entity.isNull()
                           : link != nullptr && link->entity == room.at(parent);
    }

    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    OutlinerPanel* outliner = nullptr;
};

} // namespace

TEST_CASE("OutlinerPanel: a click selects a row, Ctrl adds to it, and the arrow closes a parent",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    for (const u64 id : {0x10U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U}) {
        CHECK(frames.shows(fixture.row(id)));
    }
    // The rows in the scene's order, top to bottom: the room, then its door.
    CHECK(frames.rectOf(fixture.row(0x10)).position.y > frames.rectOf(fixture.row(0x11)).position.y);

    frames.click(fixture.row(0x11));
    CHECK(teserra::editor::test::selected(fixture.room.document) == std::vector<u64>{0x11});
    CHECK(frames.scene.world().get<scene::UiToggle>(fixture.row(0x11)).on);
    frames.holding(platform::Key::LeftControl, [&] { frames.click(fixture.row(0x14)); });
    CHECK(fixture.room.document.selection().size() == 2);
    CHECK(fixture.room.document.isSelected(0x14));
    // A selection made elsewhere shows on the rows.
    const std::vector<u64> camera{0x13};
    fixture.room.document.select(std::span<const u64>(camera));
    frames.settle();
    CHECK_FALSE(frames.scene.world().get<scene::UiToggle>(fixture.row(0x11)).on);
    CHECK(frames.scene.world().get<scene::UiToggle>(fixture.row(0x13)).on);

    // The room's arrow hides what is in it, and shows it again.
    frames.click(fixture.outliner->rowArrow(0x10));
    CHECK_FALSE(frames.shows(fixture.row(0x11)));
    CHECK_FALSE(frames.shows(fixture.row(0x12)));
    CHECK(frames.shows(fixture.row(0x13)));
    frames.click(fixture.outliner->rowArrow(0x10));
    CHECK(frames.shows(fixture.row(0x12)));
}

TEST_CASE("OutlinerPanel: the search keeps what matches and the parents that lead to it",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    frames.click(fixture.outliner->searchField());
    frames.type("hand");
    frames.settle();
    CHECK(frames.shows(fixture.row(0x12)));
    CHECK(frames.shows(fixture.row(0x11))); // the door leads to the handle
    CHECK(fixture.row(0x14).isNull());
    CHECK(fixture.row(0x13).isNull());
    // A search does not select or change anything.
    CHECK(fixture.room.document.selection().empty());
    CHECK_FALSE(fixture.room.document.canUndo());
}

TEST_CASE("OutlinerPanel: a row dropped on another moves the entity there, as one step to undo",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    CHECK(fixture.parentIs(0x14, 0x10));
    // The crate dropped in the middle of the door's row goes into the door.
    const Rect door = frames.rectOf(fixture.row(0x11));
    frames.drag(fixture.row(0x14), door.position + (door.size * 0.5F));
    CHECK(fixture.parentIs(0x14, 0x11));
    CHECK(fixture.room.document.history().size() == 1);
    // Its Transform is as it was, now relative to the door.
    CHECK(fixture.room.document.world().get<scene::Transform>(fixture.room.at(0x14)).position.x == 4.0F);
    REQUIRE(teserra::editor::test::undo(fixture.room.document));
    frames.settle();
    CHECK(fixture.parentIs(0x14, 0x10));
}

TEST_CASE("OutlinerPanel: a right click opens the menu of the row under it, for that row",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    const usize before = fixture.room.document.world().entityCount();
    frames.click(fixture.row(0x15), platform::MouseButton::Right);
    CHECK(teserra::editor::test::selected(fixture.room.document) == std::vector<u64>{0x15});
    REQUIRE(frames.shows(fixture.outliner->menuItem(2)));
    frames.click(fixture.outliner->menuItem(2)); // Delete
    CHECK(fixture.room.document.world().entityCount() == before - 1);
    CHECK(fixture.row(0x15).isNull());
    CHECK_FALSE(frames.shows(fixture.outliner->menuItem(2)));

    // Create child, from the menu of the door: a new entity in the door.
    frames.click(fixture.row(0x11), platform::MouseButton::Right);
    frames.click(fixture.outliner->menuItem(0));
    REQUIRE(fixture.room.document.selection().size() == 1);
    const u64 created = fixture.room.document.selection().front();
    CHECK(fixture.parentIs(created, 0x11));
    CHECK(frames.shows(fixture.row(created)));
}
