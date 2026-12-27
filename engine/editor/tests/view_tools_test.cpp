// The tools of the viewport (#1022): picking what is drawn on top, selecting with a box, the handles under
// the mouse, and moving, turning and scaling the selection with snapping to steps and to the art's pixels,
// each drag one step of the undo history.

#include <teserra/editor/view_tools.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::undo;

namespace {

// Brings the GlobalTransforms up to date, as a frame does.
void settle(RoomDocument& room) {
    room.edited.run(ecs::Phase::PostUpdate);
}

void selectIds(Document& document, std::initializer_list<u64> ids) {
    const std::vector<u64> list(ids);
    document.select(std::span<const u64>(list));
}

} // namespace

TEST_CASE("snapTo and pixelSize: whole steps, and the art's pixels", "[editor][view_tools]") {
    CHECK(snapTo(1.26F, 0.5F) == Catch::Approx(1.5F));
    CHECK(snapTo(-0.74F, 0.5F) == Catch::Approx(-0.5F));
    CHECK(snapTo(1.26F, 0.0F) == 1.26F);
    RoomDocument room;
    CHECK(pixelSize(room.document) == Catch::Approx(1.0F / 16.0F)); // the default sheets' 16 per unit
    room.document.world().insertResource<scene::PixelSnap>(scene::PixelSnap{.pixelsPerUnit = 32.0F});
    CHECK(pixelSize(room.document) == Catch::Approx(1.0F / 32.0F));
    CHECK(positionStep(room.document, {.pixels = false, .step = 0.25F}) == 0.25F);
}

TEST_CASE("pickEntity and entitiesInBox: what is under the mouse, and what a box holds",
          "[editor][view_tools]") {
    RoomDocument room;
    settle(room);
    // The door is at (2, 0), its handle at (2.5, 1), the crate at (4, 0), the camera and room at the origin.
    CHECK(pickEntity(room.document, {2.1F, 0.1F}, 0.5F) == std::optional{room.at(0x11)});
    CHECK_FALSE(pickEntity(room.document, {10.0F, 10.0F}, 0.5F).has_value());

    // A sprite on a higher layer is picked over one below it.
    ecs::World& world = room.document.world();
    world.add<scene::SpriteRenderer>(room.at(0x14), scene::SpriteRenderer{.size = {4.0F, 4.0F}, .layer = 1});
    world.add<scene::SpriteRenderer>(room.at(0x11), scene::SpriteRenderer{.size = {4.0F, 4.0F}, .layer = 5});
    settle(room);
    CHECK(pickEntity(room.document, {3.0F, 0.0F}, 0.5F) == std::optional{room.at(0x11)});

    std::vector<u64> boxed;
    for (const ecs::Entity entity : entitiesInBox(room.document, {3.0F, 1.5F}, {1.5F, -0.5F})) {
        boxed.push_back(room.document.idOf(entity));
    }
    CHECK(boxed == std::vector<u64>{0x11, 0x12});
}

TEST_CASE("handleAt: the arms, the middle square and the ring under the mouse", "[editor][view_tools]") {
    const Vec2 center{100.0F, 100.0F};
    CHECK(handleAt(ViewTool::Move, center, {150.0F, 102.0F}) == ToolHandle::MoveX);
    CHECK(handleAt(ViewTool::Move, center, {101.0F, 40.0F}) == ToolHandle::MoveY); // y up: above the middle
    CHECK(handleAt(ViewTool::Move, center, {104.0F, 96.0F}) == ToolHandle::MoveXY);
    CHECK(handleAt(ViewTool::Move, center, {150.0F, 150.0F}) == ToolHandle::None);
    CHECK(handleAt(ViewTool::Scale, center, {170.0F, 100.0F}) == ToolHandle::ScaleX);
    CHECK(handleAt(ViewTool::Rotate, center, {180.0F, 100.0F}) == ToolHandle::Rotate);
    CHECK(handleAt(ViewTool::Rotate, center, {130.0F, 100.0F}) == ToolHandle::None);
    CHECK(handleAt(ViewTool::Select, center, {104.0F, 96.0F}) == ToolHandle::None);
}

TEST_CASE("TransformDrag: a move along x is one edit, snapped to pixels", "[editor][view_tools]") {
    RoomDocument room;
    settle(room);
    const std::string original = room.file();
    selectIds(room.document, {0x14});
    const ecs::Entity crate = room.at(0x14);
    TransformDrag drag;
    drag.begin(room.document, ToolHandle::MoveX, {4.0F, 0.0F});
    const Snapping snap{.enabled = true, .pixels = true};
    drag.update(room.document, {4.5F, 3.0F}, snap);
    drag.update(room.document, {5.03F, 3.0F}, snap); // 1/16 steps: 5.03 lands on 5.0
    drag.end(room.document);
    const scene::Transform& moved = room.document.world().get<scene::Transform>(crate);
    CHECK(moved.position.x == Catch::Approx(5.0F));
    CHECK(moved.position.y == 0.0F); // x only
    CHECK(room.document.history().size() == 1);
    REQUIRE(undo(room.document));
    CHECK(room.file() == original);
}

TEST_CASE("TransformDrag: a child moves in the world, through its parent's space", "[editor][view_tools]") {
    RoomDocument room;
    ecs::World& world = room.document.world();
    world.get<scene::Transform>(room.at(0x10)).scale = Vec3{2.0F, 2.0F, 1.0F}; // the room is twice as big
    settle(room);
    selectIds(room.document, {0x14}); // the crate in the room, at (8, 0) in the world
    TransformDrag drag;
    drag.begin(room.document, ToolHandle::MoveXY, {8.0F, 0.0F});
    drag.update(room.document, {10.0F, 2.0F}, {});
    drag.end(room.document);
    const scene::Transform& crate = world.get<scene::Transform>(room.at(0x14));
    CHECK(crate.position.x == Catch::Approx(5.0F)); // 2 world units are 1 of the room's
    CHECK(crate.position.y == Catch::Approx(1.0F));
}

TEST_CASE("TransformDrag: turns and scales around the middle of the selection, snapped",
          "[editor][view_tools]") {
    RoomDocument room;
    settle(room);
    selectIds(room.document,
              {0x11, 0x14}); // the door at (2, 0) and the crate at (4, 0): the middle is (3, 0)
    TransformDrag turn;
    turn.begin(room.document, ToolHandle::Rotate, {4.0F, 0.0F});
    turn.update(room.document, {3.0F, 1.1F}, {.enabled = true, .angle = 15.0F}); // about 84 degrees: 90
    turn.end(room.document);
    ecs::World& world = room.document.world();
    const scene::Transform& door = world.get<scene::Transform>(room.at(0x11));
    CHECK(door.rotation2D() == Catch::Approx(std::numbers::pi_v<f32> / 2.0F));
    CHECK(door.position.x == Catch::Approx(3.0F).margin(1e-5));
    CHECK(door.position.y == Catch::Approx(-1.0F));

    REQUIRE(undo(room.document));
    settle(room);
    TransformDrag scale;
    scale.begin(room.document, ToolHandle::ScaleX, {4.0F, 0.0F});
    scale.update(room.document, {5.04F, 0.0F}, {.enabled = true, .scale = 0.5F}); // 2.04 times: 2
    scale.end(room.document);
    const scene::Transform& crate = world.get<scene::Transform>(room.at(0x14));
    CHECK(crate.scale.x == Catch::Approx(2.0F));
    CHECK(crate.scale.y == Catch::Approx(1.0F));
    CHECK(crate.position.x == Catch::Approx(5.0F)); // 1 from the middle, now 2
    CHECK(room.document.history().size() == 1);     // the undone turn made way for the scale
}

TEST_CASE("TransformDrag: nothing to drag without a selection", "[editor][view_tools]") {
    RoomDocument room;
    TransformDrag drag;
    drag.begin(room.document, ToolHandle::MoveXY, {0.0F, 0.0F});
    CHECK_FALSE(drag.active());
    drag.update(room.document, {1.0F, 1.0F}, {});
    CHECK_FALSE(room.document.canUndo());
}
