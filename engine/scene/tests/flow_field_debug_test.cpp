#include <teserra/scene/flow_field_debug.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using scene::FlowField;
using scene::NavGrid;

TEST_CASE("drawFlowField: arrows, walls and goals, only in the asked rectangle", "[scene][flow_field]") {
    NavGrid grid(8, 8);
    grid.setBlocked({4, 4});
    FlowField field;
    renderer::DebugDrawList draw;
    scene::drawFlowField(draw, field); // not built
    CHECK(draw.lineCount() == 0);
    field.build(grid, Vec2{0.5F, 0.5F});

    scene::drawFlowField(draw, field);
    // 62 arrows of three lines, a wall's four and the goal's cross of three.
    const usize all = (62 * 3) + 4 + 3;
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? all : 0));

    draw.clear();
    scene::drawFlowField(draw, field, {0.1F, 0.1F}, {0.9F, 0.9F}); // the goal's cell
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? 3 : 0));

    draw.clear();
    draw.setEnabled(false);
    scene::drawFlowField(draw, field);
    CHECK(draw.lineCount() == 0);
}
