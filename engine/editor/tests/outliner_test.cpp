// The rows of the outliner (#1022): the tree in the order of the scene, names and kinds, a search that keeps
// the parents that lead to what matches, and closed parents; and the panel used with the mouse.

#include <teserra/editor/panels/outliner.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/inspector.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <span>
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
    REQUIRE(frames.shows(fixture.outliner->menuItem(3)));
    frames.click(fixture.outliner->menuItem(3)); // Delete
    CHECK(fixture.room.document.world().entityCount() == before - 1);
    CHECK(fixture.row(0x15).isNull());
    CHECK_FALSE(frames.shows(fixture.outliner->menuItem(3)));

    // Create child, from the menu of the door: a new entity in the door.
    frames.click(fixture.row(0x11), platform::MouseButton::Right);
    frames.click(fixture.outliner->menuItem(0));
    REQUIRE(fixture.room.document.selection().size() == 1);
    const u64 created = fixture.room.document.selection().front();
    CHECK(fixture.parentIs(created, 0x11));
    CHECK(frames.shows(fixture.row(created)));
}

namespace {

// What a row shows that a frame could get wrong: its entity, its indent, its arrow and whether it is
// selected.
struct RowLook {
    ecs::Entity entity{};
    f32 indent = 0.0F;
    bool arrow = false;
    bool selected = false;

    bool operator==(const RowLook&) const = default;
};

std::vector<RowLook> rowLooks(OutlinerWindow& fixture) {
    std::vector<RowLook> looks;
    ecs::World& world = fixture.frames.scene.world();
    for (const u64 id : {0x10U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U}) {
        const ecs::Entity row = fixture.row(id);
        looks.push_back({.entity = row,
                         .indent = world.get<scene::UiContainer>(row).padding.x,
                         .arrow = world.get<scene::UiRect>(fixture.outliner->rowArrow(id)).visible,
                         .selected = world.get<scene::UiToggle>(row).on});
    }
    return looks;
}

} // namespace

TEST_CASE("OutlinerPanel: a drag of a value changes no row, in any frame of it",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    const std::array handle{u64{0x12}};
    fixture.room.document.select(std::span<const u64>(handle));
    frames.settle();
    auto* inspector = dynamic_cast<InspectorPanel*>(fixture.window.findPanel("Inspector"));
    REQUIRE(inspector != nullptr);
    const std::vector<RowLook> settled = rowLooks(fixture);
    CHECK(settled[2].selected);

    // The handle's x dragged sideways a step a frame: each step is an edit, and no row changes.
    const ecs::Entity x = inspector->widget("Transform", "position", 0);
    frames.hover(x);
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = true});
    frames.frame();
    const Rect field = frames.rectOf(x);
    for (int step = 1; step <= 6; ++step) {
        frames.mouse(field.position + (field.size * 0.5F) + Vec2{12.0F * static_cast<f32>(step), 0.0F});
        CHECK(rowLooks(fixture) == settled);
    }
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = false});
    frames.frame();
    CHECK(rowLooks(fixture) == settled);
    CHECK(fixture.room.document.world().get<scene::Transform>(fixture.room.at(0x12)).position.x > 0.5F);
}

TEST_CASE(
    "OutlinerPanel: a new or renamed entity changes its own row, shown right in the frame of the change",
    "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    const std::vector<RowLook> before = rowLooks(fixture);
    const scene::UiTree& tree = frames.scene.world().get<scene::UiTree>(fixture.outliner->tree());

    // A child of the crate, which had none: one row more, under it, and the crate's arrow shows at once.
    const Result<ecs::Entity> made = createEntity(fixture.room.document, "Lid", fixture.room.at(0x14));
    REQUIRE(made.has_value());
    const u64 lid = fixture.room.document.idOf(*made);
    frames.frame();
    const ecs::Entity row = fixture.row(lid);
    REQUIRE_FALSE(row.isNull());
    ecs::World& world = frames.scene.world();
    CHECK(world.get<scene::UiContainer>(row).padding.x == 2.0F * tree.indent);
    CHECK_FALSE(world.get<scene::UiRect>(fixture.outliner->rowArrow(lid)).visible);
    CHECK(world.get<scene::UiRect>(fixture.outliner->rowArrow(0x14)).visible);
    CHECK(frames.rectOf(row).position.y < frames.rectOf(fixture.row(0x14)).position.y); // under the crate
    CHECK(frames.rectOf(row).position.y > frames.rectOf(fixture.row(0x15)).position.y); // above the lamp
    std::vector<RowLook> after = rowLooks(fixture);
    after[4].arrow = false; // the crate's arrow is the change
    CHECK(after == before);

    // A new name is the text of the same row.
    REQUIRE(rename(fixture.room.document, fixture.room.at(0x11), "Gate").has_value());
    frames.frame();
    CHECK(fixture.row(0x11) == before[1].entity);
    bool named = false;
    for (const ecs::Entity child : world.get<scene::Children>(fixture.row(0x11)).entities) {
        named = named || (world.has<scene::Text>(child) && world.get<scene::Text>(child).text == "Gate");
    }
    CHECK(named);
}

TEST_CASE("OutlinerPanel: a name is typed in its row after a double click, F2 or Rename in the menu",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    Document& document = fixture.room.document;
    ecs::World& world = frames.scene.world();
    const auto nameOf = [&](u64 id) { return document.world().get<scene::Name>(fixture.room.at(id)).value; };

    // A double click on the crate's row: its name in a field, all of it selected, and Enter keeps a new one.
    frames.click(fixture.row(0x14));
    CHECK(fixture.outliner->renameField().isNull());
    frames.click(fixture.row(0x14));
    const ecs::Entity field = fixture.outliner->renameField();
    REQUIRE_FALSE(field.isNull());
    CHECK(frames.shows(field));
    CHECK(world.resource<scene::UiFocus>().focused == field);
    const scene::UiTextInput& typing = world.get<scene::UiTextInput>(field);
    CHECK(typing.text == "Crate");
    CHECK(typing.anchor == 0);
    CHECK(typing.cursor == 5);
    frames.type("Box");
    frames.key(platform::Key::Enter);
    frames.settle();
    CHECK(nameOf(0x14) == "Box");
    CHECK(document.history().size() == 1);
    CHECK(fixture.outliner->renameField().isNull());

    // F2 on the selected door, and Escape keeps the old name.
    const std::array door{u64{0x11}};
    document.select(std::span<const u64>(door));
    frames.settle();
    frames.key(platform::Key::F2);
    REQUIRE_FALSE(fixture.outliner->renameField().isNull());
    frames.type("Gate");
    frames.key(platform::Key::Escape);
    frames.settle();
    CHECK(nameOf(0x11) == "Door");
    CHECK(document.history().size() == 1);
    CHECK(fixture.outliner->renameField().isNull());

    // Rename in the lamp's menu, and a click elsewhere keeps what was typed.
    frames.click(fixture.row(0x15), platform::MouseButton::Right);
    frames.click(fixture.outliner->menuItem(2));
    REQUIRE_FALSE(fixture.outliner->renameField().isNull());
    frames.type("Torch");
    frames.click(fixture.row(0x13));
    CHECK(nameOf(0x15) == "Torch");
    CHECK(fixture.outliner->renameField().isNull());
}

TEST_CASE("OutlinerPanel: under the rows, how many entities there are and how many are selected, also while "
          "a search shows fewer",
          "[editor][outliner][window]") {
    OutlinerWindow fixture;
    WindowFrames& frames = fixture.frames;
    const ecs::Entity count = fixture.outliner->countText();
    CHECK(frames.textOf(count) == "6 entities, 0 selected");
    const std::vector<u64> two{0x11, 0x14};
    fixture.room.document.select(std::span<const u64>(two));
    frames.settle();
    CHECK(frames.textOf(count) == "6 entities, 2 selected");
    const Rect rows = frames.rectOf(fixture.outliner->tree());
    CHECK(frames.rectOf(count).position.y < rows.position.y); // under the rows, y up

    frames.click(fixture.outliner->searchField());
    frames.type("crate");
    frames.settle();
    CHECK(frames.textOf(count).starts_with("6 entities, ")); // all of them, not the rows that match
    CHECK(outlinerEntityCount(fixture.room.document) == 6);
}
