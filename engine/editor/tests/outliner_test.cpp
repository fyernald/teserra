// The rows of the outliner (#1022): the tree in the order of the scene, names and kinds, a search that keeps
// the parents that lead to what matches, and closed parents.

#include <teserra/editor/panels/outliner.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;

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
