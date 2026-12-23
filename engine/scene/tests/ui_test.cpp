// The UI layer (#431): anchored rects keep their corners at any screen size, children lay out in their
// parents, visual transforms move rects with their children, hit testing respects order and clipping, and a
// steady-state layout allocates nothing.

#include <teserra/scene/ui.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

struct Fixture {
    explicit Fixture(UVec2 output = {1280, 720}) { resize(output); }

    void resize(UVec2 output) {
        level.world().resource<UiScreen>() = {.outputSize = output, .windowSize = output};
    }

    ecs::Entity add(const UiRect& rect, ecs::Entity parent = {}) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, rect);
        if (!parent.isNull()) {
            setParent(level.world(), entity, parent);
        }
        return entity;
    }

    // PostUpdate lays out; new elements get their UiResolved at its sync point, and a second run is steady.
    void layout() {
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
    }

    Rect rectOf(ecs::Entity entity) { return level.world().get<UiResolved>(entity).rect; }

    Scene level{"ui"};
};

void checkRect(const Rect& rect, Vec2 position, Vec2 size) {
    CHECK(rect.position.x == Approx(position.x));
    CHECK(rect.position.y == Approx(position.y));
    CHECK(rect.size.x == Approx(size.x));
    CHECK(rect.size.y == Approx(size.y));
}

} // namespace

TEST_CASE("UI: anchored rects keep their corners at three screen sizes", "[scene][ui]") {
    // UI units follow the output's height: 720 units tall at every size, as wide as the aspect.
    for (const UVec2 output : {UVec2{1280, 720}, UVec2{1920, 1080}, UVec2{1000, 1000}}) {
        Fixture fixture{output};
        const ecs::Entity topLeft =
            fixture.add(UiRect::anchored({0.0F, 1.0F}, {16.0F, -16.0F}, {200.0F, 40.0F}));
        const ecs::Entity bottomRight =
            fixture.add(UiRect::anchored({1.0F, 0.0F}, {-10.0F, 10.0F}, {64.0F, 64.0F}));
        const ecs::Entity full = fixture.add(UiRect::filled(8.0F));
        const ecs::Entity center = fixture.add({.size = {100.0F, 50.0F}});
        fixture.layout();
        const Vec2 screen = uiScreenSize(UiSettings{}, output);
        CHECK(screen.y == Approx(720.0F));
        CHECK(screen.x == Approx(720.0F * static_cast<f32>(output.x) / static_cast<f32>(output.y)));
        checkRect(fixture.rectOf(topLeft), {16.0F, 720.0F - 56.0F}, {200.0F, 40.0F});
        checkRect(fixture.rectOf(bottomRight), {screen.x - 74.0F, 10.0F}, {64.0F, 64.0F});
        checkRect(fixture.rectOf(full), {8.0F, 8.0F}, screen - Vec2{16.0F});
        checkRect(fixture.rectOf(center), (screen * 0.5F) - Vec2{50.0F, 25.0F}, {100.0F, 50.0F});
    }
}

TEST_CASE("UI: children lay out in their parents and follow their visual transforms", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity panel = fixture.add(UiRect::anchored({0.0F, 0.0F}, {100.0F, 100.0F}, {200.0F, 100.0F}));
    const ecs::Entity child =
        fixture.add(UiRect::anchored({1.0F, 1.0F}, {0.0F, 0.0F}, {20.0F, 20.0F}), panel);
    const ecs::Entity stretched =
        fixture.add({.anchorMin = {0.0F, 0.0F}, .anchorMax = {1.0F, 0.5F}, .size = {-10.0F, 0.0F}}, panel);
    fixture.level.add<Transform>(panel, Transform{.position = {0.0F, 30.0F, 0.0F}});
    fixture.layout();
    checkRect(fixture.rectOf(panel), {100.0F, 100.0F}, {200.0F, 100.0F});
    checkRect(fixture.rectOf(child), {280.0F, 180.0F}, {20.0F, 20.0F});
    checkRect(fixture.rectOf(stretched), {105.0F, 100.0F}, {190.0F, 50.0F});
    const UiResolved& moved = fixture.level.world().get<UiResolved>(child);
    CHECK(moved.depth == 1);
    CHECK((moved.visual * Vec4{0.0F, 0.0F, 0.0F, 1.0F}).y == Approx(30.0F));
    // A scale of the panel grows its child around the panel's pivot.
    fixture.level.world().get<Transform>(panel).scale = {2.0F, 2.0F, 1.0F};
    fixture.layout();
    const Vec2 pivot{100.0F, 100.0F}; // the panel's pivot is its bottom-left corner
    const Vec4 corner =
        fixture.level.world().get<UiResolved>(child).visual * Vec4{280.0F, 180.0F, 0.0F, 1.0F};
    CHECK(corner.x == Approx(pivot.x + (180.0F * 2.0F)));
    CHECK(corner.y == Approx(pivot.y + 30.0F + (80.0F * 2.0F)));
}

TEST_CASE("UI: hit testing finds the topmost blocking rect, within clips", "[scene][ui]") {
    Fixture fixture;
    const auto blocking = [](Vec2 position, Vec2 size, i16 layer = 0) {
        UiRect rect = UiRect::anchored({0.0F, 0.0F}, position, size);
        rect.blocksInput = true;
        rect.layer = layer;
        return rect;
    };
    const ecs::Entity back = fixture.add(blocking({0.0F, 0.0F}, {100.0F, 100.0F}));
    const ecs::Entity front = fixture.add(blocking({50.0F, 50.0F}, {100.0F, 100.0F}, 1));
    UiRect window = UiRect::anchored({0.0F, 0.0F}, {300.0F, 300.0F}, {100.0F, 100.0F});
    window.clipChildren = true;
    const ecs::Entity clipper = fixture.add(window);
    const ecs::Entity overflowing = fixture.add(blocking({50.0F, 50.0F}, {200.0F, 200.0F}), clipper);
    UiRect hidden = blocking({600.0F, 600.0F}, {50.0F, 50.0F});
    hidden.visible = false;
    const ecs::Entity invisible = fixture.add(hidden);
    static_cast<void>(invisible);
    const ecs::Entity decoration =
        fixture.add(UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {500.0F, 500.0F}));
    static_cast<void>(decoration); // takes no input
    fixture.layout();
    ecs::World& world = fixture.level.world();

    CHECK(uiHitTest(world, {20.0F, 20.0F}) == back);
    CHECK(uiHitTest(world, {70.0F, 70.0F}) == front); // the higher layer
    CHECK(uiHitTest(world, {360.0F, 360.0F}) == overflowing);
    CHECK(uiHitTest(world, {420.0F, 420.0F}).isNull()); // outside the parent's clip
    CHECK(uiHitTest(world, {610.0F, 610.0F}).isNull()); // hidden
    CHECK(uiHitTest(world, {200.0F, 20.0F}).isNull());  // nothing that blocks
}

TEST_CASE("UI: the pointer follows the window's mouse in UI units", "[scene][ui]") {
    // A 2560x1440 output in a 1280x720 window (200 % DPI): two pixels per UI unit, one UI unit per window
    // coordinate.
    Fixture fixture;
    fixture.level.world().resource<UiScreen>() = {
        .outputSize = {2560, 1440}, .windowSize = {1280, 720}, .mousePosition = {10.0F, 20.0F}};
    UiRect button = UiRect::anchored({0.0F, 1.0F}, {0.0F, 0.0F}, {100.0F, 40.0F});
    button.blocksInput = true;
    const ecs::Entity entity = fixture.add(button);
    fixture.layout();
    fixture.level.run(ecs::Phase::PreUpdate);
    const UiPointer& pointer = fixture.level.world().resource<UiPointer>();
    CHECK(pointer.position.x == Approx(10.0F));
    CHECK(pointer.position.y == Approx(700.0F));
    CHECK(pointer.hovered == entity);
    CHECK(pointer.overUi);

    CHECK(uiScale({.referenceHeight = 720.0F, .integerScale = true}, {1920, 1080}) == 1.0F);
    CHECK(uiScale({.referenceHeight = 720.0F, .integerScale = true}, {2560, 1440}) == 2.0F);
    CHECK(uiScale({}, {0, 0}) == 0.0F);
}

TEST_CASE("UI: a steady-state layout allocates nothing", "[scene][ui]") {
    Fixture fixture;
    ecs::Entity parent{};
    for (int i = 0; i < 100; ++i) {
        parent = fixture.add({.size = {10.0F, 10.0F}}, i % 4 == 0 ? ecs::Entity{} : parent);
    }
    fixture.layout();
    fixture.layout();
    const test::AllocationCounter allocations;
    fixture.level.run(ecs::Phase::PostUpdate);
    CHECK(allocations.count() == 0);
}

// ---- containers (#708) ------------------------------------------------------------------------------------

namespace {

// A container filling a 400 x 200 area at the bottom left of the screen (y up: it spans y 0 to 200).
ecs::Entity box(Fixture& fixture, const UiContainer& container, Vec2 size = {400.0F, 200.0F}) {
    const ecs::Entity entity =
        fixture.add({.anchorMin = Vec2{0.0F}, .anchorMax = Vec2{0.0F}, .pivot = Vec2{0.0F}, .size = size});
    fixture.level.add<UiContainer>(entity, container);
    return entity;
}

ecs::Entity child(Fixture& fixture, ecs::Entity parent, Vec2 size, f32 grow = 0.0F) {
    const ecs::Entity entity = fixture.add({.size = size}, parent);
    if (grow > 0.0F) {
        fixture.level.add<UiLayoutItem>(entity, UiLayoutItem{.grow = grow});
    }
    return entity;
}

} // namespace

TEST_CASE("UiContainer: a vertical column places children from the top with spacing and padding",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity column = box(
        fixture, {.kind = UiLayoutKind::Vertical, .spacing = 10.0F, .padding = {20.0F, 5.0F, 20.0F, 15.0F}});
    const ecs::Entity first = child(fixture, column, {50.0F, 40.0F});
    const ecs::Entity second = child(fixture, column, {50.0F, 60.0F});
    fixture.layout();
    // Inner: x 20 to 380, y 5 to 185 (the top is 200 - 15). Stretch across: the full inner width.
    checkRect(fixture.rectOf(first), {20.0F, 145.0F}, {360.0F, 40.0F}); // top at 185
    checkRect(fixture.rectOf(second), {20.0F, 75.0F}, {360.0F, 60.0F}); // 10 below the first
}

TEST_CASE("UiContainer: a horizontal row, with children that keep their size and are aligned across",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity row =
        box(fixture, {.kind = UiLayoutKind::Horizontal, .spacing = 8.0F, .cross = UiAlign::Center});
    const ecs::Entity a = child(fixture, row, {100.0F, 40.0F});
    const ecs::Entity b = child(fixture, row, {60.0F, 80.0F});
    fixture.layout();
    checkRect(fixture.rectOf(a), {0.0F, 80.0F}, {100.0F, 40.0F}); // centered in the 200 high row
    checkRect(fixture.rectOf(b), {108.0F, 60.0F}, {60.0F, 80.0F});
}

TEST_CASE("UiContainer: the free room goes to the children that grow, in proportion", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity row = box(fixture, {.kind = UiLayoutKind::Horizontal, .spacing = 10.0F});
    const ecs::Entity fixed = child(fixture, row, {100.0F, 50.0F});
    const ecs::Entity one = child(fixture, row, {0.0F, 50.0F}, 1.0F);
    const ecs::Entity two = child(fixture, row, {0.0F, 50.0F}, 2.0F);
    fixture.layout();
    // 400 - 100 - 2 * 10 spacing = 280 free: a third (93.33) and two thirds (186.67).
    checkRect(fixture.rectOf(fixed), {0.0F, 0.0F}, {100.0F, 200.0F});
    CHECK(fixture.rectOf(one).size.x == Approx(280.0F / 3.0F));
    CHECK(fixture.rectOf(two).size.x == Approx(280.0F * 2.0F / 3.0F));
    CHECK(fixture.rectOf(one).position.x == Approx(110.0F));
    CHECK(fixture.rectOf(two).position.x == Approx(110.0F + (280.0F / 3.0F) + 10.0F));
}

TEST_CASE("UiContainer: without growth the children sit at the start, the middle or the end", "[scene][ui]") {
    for (const auto& [align, expected] : {std::pair{UiAlign::Start, 0.0F}, std::pair{UiAlign::Center, 150.0F},
                                          std::pair{UiAlign::End, 300.0F}}) {
        Fixture fixture;
        const ecs::Entity row = box(fixture, {.kind = UiLayoutKind::Horizontal, .main = align});
        const ecs::Entity a = child(fixture, row, {100.0F, 40.0F});
        fixture.layout();
        CHECK(fixture.rectOf(a).position.x == Approx(expected));
    }
}

TEST_CASE("UiContainer: a grid fills rows of equal columns, and the row is as tall as its tallest",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity grid = box(fixture, {.kind = UiLayoutKind::Grid, .spacing = 10.0F, .columns = 3});
    std::vector<ecs::Entity> cells;
    cells.reserve(5);
    const std::array<f32, 5> heights{30.0F, 50.0F, 20.0F, 40.0F, 40.0F};
    for (const f32 height : heights) {
        cells.push_back(child(fixture, grid, {10.0F, height}));
    }
    fixture.layout();
    // Cell width (400 - 2 * 10) / 3; the first row is 50 tall (its tallest), the second 40, from the top (y
    // 200).
    const f32 cellWidth = 380.0F / 3.0F;
    checkRect(fixture.rectOf(cells[0]), {0.0F, 150.0F}, {cellWidth, 50.0F});
    checkRect(fixture.rectOf(cells[1]), {cellWidth + 10.0F, 150.0F}, {cellWidth, 50.0F});
    checkRect(fixture.rectOf(cells[2]), {(2.0F * (cellWidth + 10.0F)), 150.0F}, {cellWidth, 50.0F});
    checkRect(fixture.rectOf(cells[3]), {0.0F, 100.0F}, {cellWidth, 40.0F}); // 150 - 10 spacing - 40
    checkRect(fixture.rectOf(cells[4]), {cellWidth + 10.0F, 100.0F}, {cellWidth, 40.0F});
}

TEST_CASE("UiContainer: a wrap fills rows from the left and starts a new one for a child that does not fit",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity wrap = box(fixture, {.kind = UiLayoutKind::Wrap, .spacing = 10.0F});
    const ecs::Entity a = child(fixture, wrap, {150.0F, 30.0F});
    const ecs::Entity b = child(fixture, wrap, {150.0F, 50.0F});
    const ecs::Entity c = child(fixture, wrap, {150.0F, 20.0F}); // 150 + 10 + 150 + 10 + 150 > 400
    const ecs::Entity wide = child(fixture, wrap, {500.0F, 40.0F});
    const ecs::Entity d = child(fixture, wrap, {60.0F, 40.0F});
    fixture.layout();
    // Row 1 (a, b) is 50 tall from the top (y 200); row 2 (c) 20 tall; the wide one has a row of its own.
    checkRect(fixture.rectOf(a), {0.0F, 150.0F}, {150.0F, 50.0F}); // stretched to the row
    checkRect(fixture.rectOf(b), {160.0F, 150.0F}, {150.0F, 50.0F});
    checkRect(fixture.rectOf(c), {0.0F, 120.0F}, {150.0F, 20.0F});   // 150 - 10 - 20
    checkRect(fixture.rectOf(wide), {0.0F, 70.0F}, {500.0F, 40.0F}); // overflows its row
    checkRect(fixture.rectOf(d), {0.0F, 20.0F}, {60.0F, 40.0F});
}

TEST_CASE("UiContainer: a wrap places each row with main and each child in its row with cross",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity wrap =
        box(fixture,
            {.kind = UiLayoutKind::Wrap, .spacing = 10.0F, .main = UiAlign::Center, .cross = UiAlign::End});
    const ecs::Entity a = child(fixture, wrap, {100.0F, 30.0F});
    const ecs::Entity b = child(fixture, wrap, {100.0F, 60.0F});
    const ecs::Entity c = child(fixture, wrap, {300.0F, 20.0F});
    fixture.layout();
    // Row 1 is 210 wide in 400: it starts at 95. a sits at the bottom of the 60 tall row.
    checkRect(fixture.rectOf(a), {95.0F, 140.0F}, {100.0F, 30.0F});
    checkRect(fixture.rectOf(b), {205.0F, 140.0F}, {100.0F, 60.0F});
    checkRect(fixture.rectOf(c), {50.0F, 110.0F}, {300.0F, 20.0F}); // 140 - 10 - 20, centered
}

TEST_CASE("UiLayoutItem: a growing child stops at its maximum and the others take the rest", "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity row = box(fixture, {.kind = UiLayoutKind::Horizontal});
    const ecs::Entity capped = child(fixture, row, {0.0F, 50.0F}, 1.0F);
    fixture.level.world().get<UiLayoutItem>(capped).maxSize = {50.0F, 0.0F};
    const ecs::Entity one = child(fixture, row, {0.0F, 50.0F}, 1.0F);
    const ecs::Entity two = child(fixture, row, {0.0F, 50.0F}, 2.0F);
    fixture.layout();
    // A quarter of 400 is 100, past the 50 of the cap: the other 350 is shared one to two.
    CHECK(fixture.rectOf(capped).size.x == Approx(50.0F));
    CHECK(fixture.rectOf(one).size.x == Approx(350.0F / 3.0F));
    CHECK(fixture.rectOf(two).size.x == Approx(350.0F * 2.0F / 3.0F));
    CHECK(fixture.rectOf(two).position.x == Approx(50.0F + (350.0F / 3.0F)));
}

TEST_CASE("UiLayoutItem: limits hold across the layout direction and a minimum overflows a small container",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity column = box(fixture, {.kind = UiLayoutKind::Vertical}, {100.0F, 200.0F});
    const ecs::Entity narrow = child(fixture, column, {0.0F, 40.0F});
    fixture.level.add<UiLayoutItem>(narrow, UiLayoutItem{.maxSize = {60.0F, 0.0F}});
    const ecs::Entity wide = child(fixture, column, {0.0F, 10.0F});
    fixture.level.add<UiLayoutItem>(wide, UiLayoutItem{.minSize = {150.0F, 30.0F}});
    fixture.layout();
    checkRect(fixture.rectOf(narrow), {0.0F, 160.0F}, {60.0F, 40.0F}); // stretched, then held at 60
    checkRect(fixture.rectOf(wide), {0.0F, 130.0F}, {150.0F, 30.0F});  // wider than the 100 of the column

    Fixture gridFixture;
    const ecs::Entity grid = box(gridFixture, {.kind = UiLayoutKind::Grid, .columns = 2});
    const ecs::Entity cell = child(gridFixture, grid, {10.0F, 30.0F});
    gridFixture.level.add<UiLayoutItem>(cell, UiLayoutItem{.maxSize = {80.0F, 0.0F}});
    gridFixture.layout();
    checkRect(gridFixture.rectOf(cell), {0.0F, 170.0F}, {80.0F, 30.0F}); // in a 200 wide cell
}

TEST_CASE("UiContainer: hidden children take no room, containers nest, and a nudge moves a child",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity column = box(fixture, {.kind = UiLayoutKind::Vertical, .spacing = 10.0F});
    const ecs::Entity top = child(fixture, column, {50.0F, 40.0F});
    const ecs::Entity hidden = child(fixture, column, {50.0F, 500.0F});
    fixture.level.world().get<UiRect>(hidden).visible = false;
    // A nested row of two, 60 tall.
    const ecs::Entity row = child(fixture, column, {0.0F, 60.0F});
    fixture.level.add<UiContainer>(row, UiContainer{.kind = UiLayoutKind::Horizontal, .spacing = 4.0F});
    const ecs::Entity left = child(fixture, row, {30.0F, 10.0F});
    const ecs::Entity right = child(fixture, row, {30.0F, 10.0F});
    fixture.level.world().get<UiRect>(top).position = {5.0F, -3.0F}; // a nudge from the place it is given
    fixture.layout();
    checkRect(fixture.rectOf(top), {5.0F, 157.0F}, {400.0F, 40.0F}); // 160 - 3
    checkRect(fixture.rectOf(row), {0.0F, 90.0F},
              {400.0F, 60.0F}); // after 40 and a spacing, the hidden one skipped
    checkRect(fixture.rectOf(left), {0.0F, 90.0F}, {30.0F, 60.0F});
    checkRect(fixture.rectOf(right), {34.0F, 90.0F}, {30.0F, 60.0F});
    CHECK_FALSE(fixture.level.world().get<UiResolved>(hidden).visible);
}

TEST_CASE("UiContainer: a container follows its own rect when the screen changes, and a steady frame "
          "allocates nothing",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity column = fixture.add(UiRect::filled(10.0F));
    fixture.level.add<UiContainer>(column, UiContainer{.kind = UiLayoutKind::Vertical, .spacing = 6.0F});
    std::vector<ecs::Entity> rows;
    rows.reserve(20);
    for (int index = 0; index < 20; ++index) {
        rows.push_back(child(fixture, column, {0.0F, 20.0F}));
    }
    fixture.layout();
    const Vec2 screen = uiScreenSize(UiSettings{}, {1280, 720});
    CHECK(fixture.rectOf(rows[0]).size.x == Approx(screen.x - 20.0F)); // stretched across the inset container
    fixture.resize({1920, 1080});
    fixture.layout();
    CHECK(fixture.rectOf(rows[0]).size.x == Approx(uiScreenSize(UiSettings{}, {1920, 1080}).x - 20.0F));
    fixture.layout();
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PostUpdate);
    CHECK(counter.count() == 0);
}

// ---- scrolling (#592) -------------------------------------------------------------------------------------

namespace {

// A vertical list scrolling five rows of 60 in the 400 x 200 box at the bottom left: 300 of content.
struct ScrollList {
    explicit ScrollList(Fixture& fixture, const UiScroll& scroll = {}) {
        list = box(fixture, {.kind = UiLayoutKind::Vertical});
        fixture.level.add<UiScroll>(list, scroll);
        rows.reserve(5);
        for (int index = 0; index < 5; ++index) {
            rows.push_back(child(fixture, list, {400.0F, 60.0F}));
        }
    }

    ecs::Entity list{};
    std::vector<ecs::Entity> rows;
};

UiScroll& scrollOf(Fixture& fixture, ecs::Entity entity) {
    return fixture.level.world().get<UiScroll>(entity);
}

} // namespace

TEST_CASE("UiScroll: a list measures its content, moves its rows by the offset and keeps the offset in range",
          "[scene][ui][scroll]") {
    Fixture fixture;
    ScrollList list(fixture);
    fixture.layout();
    const UiScroll& scroll = scrollOf(fixture, list.list);
    CHECK(scroll.contentSize.y == Approx(300.0F));
    CHECK(scroll.viewSize.y == Approx(200.0F));
    CHECK(scroll.maxOffset() == Vec2{0.0F, 100.0F});
    checkRect(fixture.rectOf(list.rows[0]), {0.0F, 140.0F},
              {400.0F, 60.0F}); // at the top, as without a scroll

    scrollOf(fixture, list.list).offset = {25.0F, 50.0F}; // x does not scroll
    fixture.layout();
    CHECK(scroll.offset == Vec2{0.0F, 50.0F});
    checkRect(fixture.rectOf(list.rows[0]), {0.0F, 190.0F}, {400.0F, 60.0F}); // 50 up
    checkRect(fixture.rectOf(list.rows[4]), {0.0F, -50.0F}, {400.0F, 60.0F});

    scrollOf(fixture, list.list).offset = {0.0F, 500.0F};
    fixture.layout();
    CHECK(scroll.offset.y == Approx(100.0F)); // the last row rests on the bottom
    checkRect(fixture.rectOf(list.rows[4]), {0.0F, 0.0F}, {400.0F, 60.0F});

    // The rows are cut to the list, which takes the mouse only where it shows them.
    const UiResolved& row = fixture.level.world().get<UiResolved>(list.rows[0]);
    CHECK(row.clipped);
    checkRect(row.clip, {0.0F, 0.0F}, {400.0F, 200.0F});

    // Content that fits does not scroll.
    Fixture small;
    ScrollList shortList(small);
    small.level.world().get<UiRect>(shortList.list).size = {400.0F, 400.0F};
    scrollOf(small, shortList.list).offset = {0.0F, 30.0F};
    small.layout();
    CHECK(scrollOf(small, shortList.list).offset == Vec2{0.0F});
    CHECK(scrollOf(small, shortList.list).contentSize.y == Approx(400.0F));
}

TEST_CASE("UiScroll: a row scrolls sideways and a grid's rows scroll down, inside the padding",
          "[scene][ui][scroll]") {
    Fixture fixture;
    const ecs::Entity row = box(
        fixture, {.kind = UiLayoutKind::Horizontal, .spacing = 10.0F, .padding = {5.0F, 0.0F, 5.0F, 0.0F}});
    fixture.level.add<UiScroll>(row,
                                UiScroll{.offset = {30.0F, 0.0F}, .horizontal = true, .vertical = false});
    std::vector<ecs::Entity> items;
    items.reserve(3);
    for (int index = 0; index < 3; ++index) {
        items.push_back(child(fixture, row, {150.0F, 50.0F}));
    }
    fixture.layout();
    const UiScroll& sideways = scrollOf(fixture, row);
    CHECK(sideways.viewSize.x == Approx(390.0F));
    CHECK(sideways.contentSize.x == Approx(470.0F)); // three of 150 and two gaps of 10
    CHECK(fixture.rectOf(items[0]).position.x == Approx(5.0F - 30.0F));
    CHECK(fixture.rectOf(items[2]).position.x == Approx(5.0F - 30.0F + 320.0F));

    Fixture gridFixture;
    const ecs::Entity grid = box(gridFixture, {.kind = UiLayoutKind::Grid, .columns = 2});
    gridFixture.level.add<UiScroll>(grid, UiScroll{.offset = {0.0F, 70.0F}});
    std::vector<ecs::Entity> cells;
    cells.reserve(8);
    for (int index = 0; index < 8; ++index) {
        cells.push_back(child(gridFixture, grid, {100.0F, 80.0F}));
    }
    gridFixture.layout();
    CHECK(scrollOf(gridFixture, grid).contentSize.y == Approx(320.0F)); // four rows of 80
    CHECK(gridFixture.rectOf(cells[0]).position.y == Approx(120.0F + 70.0F));
    CHECK(gridFixture.rectOf(cells[7]).position.y == Approx(-120.0F + 70.0F));
}

TEST_CASE("UiScroll: the wheel scrolls the innermost list under the mouse that can still move that way",
          "[scene][ui][scroll]") {
    Fixture fixture;
    ScrollList outer(fixture, {.wheelStep = 30.0F});
    // An inner list of 100 x 60 in the first row of the outer one, with rows of 40: 160 of content.
    const ecs::Entity inner = fixture.add(UiRect::filled(), outer.rows[0]);
    fixture.level.add<UiContainer>(inner, UiContainer{.kind = UiLayoutKind::Vertical});
    fixture.level.add<UiScroll>(inner, UiScroll{.wheelStep = 50.0F});
    for (int index = 0; index < 4; ++index) {
        child(fixture, inner, {0.0F, 40.0F});
    }
    fixture.layout();
    UiScreen& screen = fixture.level.world().resource<UiScreen>();
    const auto wheel = [&](Vec2 ui, f32 notches) {
        screen.mousePosition = {ui.x, 720.0F - ui.y};
        screen.scroll = {0.0F, notches};
        fixture.level.run(ecs::Phase::PreUpdate);
        screen.scroll = Vec2{0.0F};
        fixture.layout();
    };

    wheel({200.0F, 170.0F}, -1.0F); // down, over the inner list
    CHECK(scrollOf(fixture, inner).offset.y == Approx(50.0F));
    CHECK(scrollOf(fixture, outer.list).offset.y == Approx(0.0F));
    wheel({200.0F, 170.0F}, -3.0F);
    CHECK(scrollOf(fixture, inner).offset.y == Approx(100.0F)); // its end
    wheel({200.0F, 170.0F}, -1.0F); // the inner list cannot go further: the outer one scrolls
    CHECK(scrollOf(fixture, outer.list).offset.y == Approx(30.0F));
    wheel({200.0F, 20.0F}, 2.0F); // up, over the outer list only
    CHECK(scrollOf(fixture, outer.list).offset.y == Approx(0.0F));
    wheel({600.0F, 100.0F}, -1.0F); // outside both
    CHECK(scrollOf(fixture, outer.list).offset.y == Approx(0.0F));

    // A list that only scrolls sideways takes the wheel turned up and down.
    Fixture rowFixture;
    const ecs::Entity row = box(rowFixture, {.kind = UiLayoutKind::Horizontal});
    rowFixture.level.add<UiScroll>(row, UiScroll{.horizontal = true, .vertical = false});
    for (int index = 0; index < 3; ++index) {
        child(rowFixture, row, {200.0F, 50.0F});
    }
    rowFixture.layout();
    UiScreen& rowScreen = rowFixture.level.world().resource<UiScreen>();
    rowScreen.mousePosition = {100.0F, 620.0F};
    rowScreen.scroll = {0.0F, -1.0F};
    rowFixture.level.run(ecs::Phase::PreUpdate);
    CHECK(scrollOf(rowFixture, row).offset.x == Approx(40.0F));
}

TEST_CASE(
    "UiScroll: scrolling into view shows a row just enough, through nested lists, and allocates nothing",
    "[scene][ui][scroll]") {
    Fixture fixture;
    ScrollList list(fixture);
    fixture.layout();
    ecs::World& world = fixture.level.world();

    uiScrollIntoView(world, list.rows[3]); // from y -40 to 20: 40 below the view
    fixture.layout();
    CHECK(scrollOf(fixture, list.list).offset.y == Approx(40.0F));
    CHECK(fixture.rectOf(list.rows[3]).position.y == Approx(0.0F));
    uiScrollIntoView(world, list.rows[2]); // already shown: nothing moves
    fixture.layout();
    CHECK(scrollOf(fixture, list.list).offset.y == Approx(40.0F));
    uiScrollIntoView(world, list.rows[0]);
    fixture.layout();
    CHECK(scrollOf(fixture, list.list).offset.y == Approx(0.0F));
    uiScrollIntoView(world, list.list); // in no scrolling container
    CHECK(scrollOf(fixture, list.list).offset.y == Approx(0.0F));

    // Nested: the deepest row of an inner list at the bottom of the outer one.
    const ecs::Entity inner = fixture.add(UiRect::filled(), list.rows[4]);
    fixture.level.add<UiContainer>(inner, UiContainer{.kind = UiLayoutKind::Vertical});
    fixture.level.add<UiScroll>(inner);
    std::vector<ecs::Entity> innerRows;
    innerRows.reserve(3);
    for (int index = 0; index < 3; ++index) {
        innerRows.push_back(child(fixture, inner, {0.0F, 40.0F}));
    }
    fixture.layout();
    uiScrollIntoView(world, innerRows[2]);
    fixture.layout();
    CHECK(scrollOf(fixture, inner).offset.y == Approx(60.0F));
    CHECK(scrollOf(fixture, list.list).offset.y == Approx(100.0F));
    const Rect shown = fixture.rectOf(innerRows[2]);
    CHECK(shown.position.y >= -1e-3F);
    CHECK(shown.position.y + shown.size.y <= 200.0F + 1e-3F);

    fixture.layout();
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PostUpdate);
    uiScrollIntoView(world, list.rows[0]);
    CHECK(counter.count() == 0);
}

// ---- fitting the content (#592) --------------------------------------------------------------------------

namespace {

// A box at the bottom left whose container fits its content on the axes asked for.
ecs::Entity fitting(Fixture& fixture, UiContainer container, bool width, bool height,
                    Vec2 size = {400.0F, 200.0F}) {
    container.fitWidth = width;
    container.fitHeight = height;
    return box(fixture, container, size);
}

} // namespace

TEST_CASE("UiContainer: a column that fits takes the size of its children, with spacing and padding",
          "[scene][ui][fit]") {
    Fixture fixture;
    const ecs::Entity column = fitting(
        fixture, {.kind = UiLayoutKind::Vertical, .spacing = 10.0F, .padding = Vec4{5.0F}}, true, true);
    const ecs::Entity first = child(fixture, column, {80.0F, 30.0F});
    const ecs::Entity second = child(fixture, column, {120.0F, 40.0F});
    const ecs::Entity hidden = fixture.add({.size = {500.0F, 500.0F}, .visible = false}, column);
    fixture.layout();
    // The widest child and the heights with one gap: 120 by 80, and 5 of padding on every side.
    checkRect(fixture.rectOf(column), {0.0F, 0.0F}, {130.0F, 90.0F});
    checkRect(fixture.rectOf(first), {5.0F, 55.0F}, {120.0F, 30.0F}); // stretched across, its top at 85
    checkRect(fixture.rectOf(second), {5.0F, 5.0F}, {120.0F, 40.0F});
    CHECK_FALSE(fixture.level.world().get<UiResolved>(hidden).visible);

    // A child that grows makes the container grow with it the same frame.
    fixture.level.world().get<UiRect>(second).size.y = 100.0F;
    fixture.level.run(ecs::Phase::PostUpdate);
    checkRect(fixture.rectOf(column), {0.0F, 0.0F}, {130.0F, 150.0F});
}

TEST_CASE("UiContainer: a row can fit only its height and keep its own width", "[scene][ui][fit]") {
    Fixture fixture;
    const ecs::Entity row = fitting(
        fixture, {.kind = UiLayoutKind::Horizontal, .padding = {0.0F, 4.0F, 0.0F, 6.0F}}, false, true);
    const ecs::Entity a = child(fixture, row, {50.0F, 20.0F});
    const ecs::Entity b = child(fixture, row, {60.0F, 70.0F});
    fixture.layout();
    checkRect(fixture.rectOf(row), {0.0F, 0.0F}, {400.0F, 80.0F}); // the tallest child and the padding
    checkRect(fixture.rectOf(a), {0.0F, 4.0F}, {50.0F, 70.0F});
    checkRect(fixture.rectOf(b), {50.0F, 4.0F}, {60.0F, 70.0F});
}

TEST_CASE("UiContainer: a grid fits columns of its widest child, and a wrap fits its rows",
          "[scene][ui][fit]") {
    Fixture fixture;
    const ecs::Entity grid =
        fitting(fixture, {.kind = UiLayoutKind::Grid, .spacing = 10.0F, .columns = 3}, true, true);
    std::vector<ecs::Entity> cells;
    cells.reserve(5);
    const std::array<Vec2, 5> sizes{Vec2{20.0F, 30.0F}, Vec2{40.0F, 50.0F}, Vec2{30.0F, 20.0F},
                                    Vec2{10.0F, 40.0F}, Vec2{10.0F, 40.0F}};
    for (const Vec2 size : sizes) {
        cells.push_back(child(fixture, grid, size));
    }
    // Fewer children than columns: only the columns they fill.
    const ecs::Entity pair =
        fitting(fixture, {.kind = UiLayoutKind::Grid, .spacing = 10.0F, .columns = 3}, true, true);
    child(fixture, pair, {25.0F, 10.0F});
    child(fixture, pair, {15.0F, 10.0F});
    fixture.layout();
    // Three columns of 40 with two gaps; rows of 50 and 40 with one gap.
    checkRect(fixture.rectOf(grid), {0.0F, 0.0F}, {140.0F, 100.0F});
    checkRect(fixture.rectOf(cells[1]), {50.0F, 50.0F}, {40.0F, 50.0F});
    checkRect(fixture.rectOf(cells[4]), {50.0F, 0.0F}, {40.0F, 40.0F});
    checkRect(fixture.rectOf(pair), {0.0F, 0.0F}, {60.0F, 10.0F});

    Fixture wraps;
    // Fitting only its height, a wrap breaks its rows at its own width: 150 + 10 + 150 fit in 400, the
    // third child starts a row.
    const ecs::Entity tall = fitting(wraps, {.kind = UiLayoutKind::Wrap, .spacing = 10.0F}, false, true);
    // Fitting its width too, it is one row.
    const ecs::Entity wide = fitting(wraps, {.kind = UiLayoutKind::Wrap, .spacing = 10.0F}, true, true);
    for (const ecs::Entity wrap : {tall, wide}) {
        child(wraps, wrap, {150.0F, 30.0F});
        child(wraps, wrap, {150.0F, 50.0F});
        child(wraps, wrap, {150.0F, 20.0F});
    }
    wraps.layout();
    checkRect(wraps.rectOf(tall), {0.0F, 0.0F}, {400.0F, 80.0F}); // rows of 50 and 20 with a gap
    checkRect(wraps.rectOf(wide), {0.0F, 0.0F}, {470.0F, 50.0F});
}

TEST_CASE("UiContainer: containers that fit nest, and a centered one stays centered", "[scene][ui][fit]") {
    Fixture fixture;
    const ecs::Entity outer = fitting(fixture, {.kind = UiLayoutKind::Vertical}, true, true);
    const ecs::Entity inner = fixture.add({.size = {0.0F, 0.0F}}, outer);
    fixture.level.add<UiContainer>(
        inner,
        UiContainer{.kind = UiLayoutKind::Horizontal, .spacing = 5.0F, .fitWidth = true, .fitHeight = true});
    child(fixture, inner, {30.0F, 20.0F});
    child(fixture, inner, {40.0F, 25.0F});
    child(fixture, outer, {60.0F, 10.0F});
    fixture.layout();
    // The row is 75 by 25; the column the widest of 75 and 60, and 25 + 10 tall.
    checkRect(fixture.rectOf(outer), {0.0F, 0.0F}, {75.0F, 35.0F});
    checkRect(fixture.rectOf(inner), {0.0F, 10.0F}, {75.0F, 25.0F});

    Fixture centered;
    const ecs::Entity panel = centered.add(UiRect::anchored(Vec2{0.5F}, Vec2{0.0F}, Vec2{1.0F}));
    centered.level.add<UiContainer>(panel,
                                    UiContainer{.padding = Vec4{10.0F}, .fitWidth = true, .fitHeight = true});
    child(centered, panel, {200.0F, 100.0F});
    centered.layout();
    const Vec2 screen = uiScreenSize(UiSettings{}, {1280, 720});
    checkRect(centered.rectOf(panel), (screen * 0.5F) - Vec2{110.0F, 60.0F}, {220.0F, 120.0F});
}

TEST_CASE("UiContainer: a fitting list stays within its limits and scrolls what does not fit",
          "[scene][ui][fit]") {
    Fixture fixture;
    ScrollList list(fixture);
    fixture.level.world().get<UiContainer>(list.list).fitHeight = true;
    fixture.level.add<UiLayoutItem>(list.list,
                                    UiLayoutItem{.minSize = {0.0F, 40.0F}, .maxSize = {0.0F, 100.0F}});
    fixture.layout();
    // Five rows of 60 want 300; the list stops at 100 and scrolls the rest.
    checkRect(fixture.rectOf(list.list), {0.0F, 0.0F}, {400.0F, 100.0F});
    CHECK(scrollOf(fixture, list.list).contentSize.y == Approx(300.0F));
    CHECK(scrollOf(fixture, list.list).maxOffset() == Vec2{0.0F, 200.0F});
    checkRect(fixture.rectOf(list.rows[0]), {0.0F, 40.0F}, {400.0F, 60.0F});

    // With every row hidden it keeps its minimum.
    for (const ecs::Entity row : list.rows) {
        fixture.level.world().get<UiRect>(row).visible = false;
    }
    fixture.layout();
    checkRect(fixture.rectOf(list.list), {0.0F, 0.0F}, {400.0F, 40.0F});
}

TEST_CASE("UiContainer: a steady frame with fitting containers allocates nothing", "[scene][ui][fit]") {
    Fixture fixture;
    const ecs::Entity column =
        fitting(fixture, {.kind = UiLayoutKind::Vertical, .spacing = 2.0F}, true, true);
    for (int index = 0; index < 20; ++index) {
        const ecs::Entity row = fixture.add({.size = {0.0F, 0.0F}}, column);
        fixture.level.add<UiContainer>(
            row, UiContainer{.kind = UiLayoutKind::Horizontal, .fitWidth = true, .fitHeight = true});
        child(fixture, row, {10.0F, 8.0F});
        child(fixture, row, {12.0F, 6.0F});
    }
    fixture.layout();
    checkRect(fixture.rectOf(column), {0.0F, 0.0F}, {22.0F, (20.0F * 8.0F) + (19.0F * 2.0F)});
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PostUpdate);
    CHECK(counter.count() == 0);
}

// ---- the player's scale (#724)
// -----------------------------------------------------------------------------

TEST_CASE("UiSettings: the player's scale multiplies the pixels per unit and shrinks the screen in UI units",
          "[scene][ui]") {
    UiSettings settings;
    const UVec2 output{1280, 720};
    CHECK(uiScale(settings, output) == Approx(1.0F));
    CHECK(uiScreenSize(settings, output).x == Approx(1280.0F));
    settings.userScale = 2.0F;
    CHECK(uiScale(settings, output) == Approx(2.0F));
    CHECK(uiScreenSize(settings, output).x == Approx(640.0F));
    CHECK(uiScreenSize(settings, output).y == Approx(360.0F));
    // Safe limits: nothing smaller than half or bigger than three times.
    settings.userScale = 0.1F;
    CHECK(uiScale(settings, output) == Approx(kMinUiUserScale));
    settings.userScale = 50.0F;
    CHECK(uiScale(settings, output) == Approx(kMaxUiUserScale));
    // A handheld's own size multiplies the player's, within the same limits.
    settings.userScale = 1.0F;
    settings.deviceScale = 1.5F;
    CHECK(uiScale(settings, output) == Approx(1.5F));
    settings.userScale = 2.5F;
    CHECK(uiScale(settings, output) == Approx(kMaxUiUserScale));
    settings.userScale = 1.0F;
    settings.deviceScale = 0.0F;
    CHECK(uiScale(settings, output) == Approx(kMinUiUserScale));
    settings.deviceScale = 1.0F;
    // Pixel art keeps whole numbers: the product rounds down, at least 1.
    settings = {.integerScale = true, .userScale = 1.5F};
    CHECK(uiScale(settings, {1920, 1080}) == Approx(2.0F)); // 1.5 * 1.5 = 2.25
    CHECK(uiScale(settings, {640, 720}) == Approx(1.0F));
}

TEST_CASE("UiSettings: anchored rects keep their corners and a container follows when the scale grows",
          "[scene][ui]") {
    Fixture fixture;
    const ecs::Entity corner = fixture.add(UiRect::anchored({1.0F, 1.0F}, {-10.0F, -10.0F}, {100.0F, 40.0F}));
    const ecs::Entity column = fixture.add(UiRect::filled(0.0F));
    fixture.level.add<UiContainer>(column, UiContainer{.kind = UiLayoutKind::Vertical});
    const ecs::Entity row = fixture.add({.size = {0.0F, 50.0F}}, column);
    fixture.layout();
    CHECK(fixture.rectOf(corner).position.x + fixture.rectOf(corner).size.x == Approx(1280.0F - 10.0F));
    fixture.level.world().resource<UiSettings>().userScale = 2.0F;
    fixture.layout();
    // The screen is 640 by 360 UI units now: the corner's rect still sits 10 units from the top right, the
    // same units twice the pixels, and the column fills the smaller screen.
    CHECK(fixture.rectOf(corner).position.x + fixture.rectOf(corner).size.x == Approx(640.0F - 10.0F));
    CHECK(fixture.rectOf(corner).position.y + fixture.rectOf(corner).size.y == Approx(360.0F - 10.0F));
    CHECK(fixture.rectOf(row).size.x == Approx(640.0F));
}

TEST_CASE("UI: uiToWindow undoes windowToUi, with a window smaller than its output", "[scene][ui]") {
    const UiSettings settings{.referenceHeight = 360.0F};
    // A 1280 x 720 output in a 640 x 360 window (a display scale of 2): two pixels per UI unit.
    const UiScreen screen{.outputSize = {1280, 720}, .windowSize = {640, 360}};

    CHECK(uiToWindow(settings, screen, Vec2{0.0F, 0.0F}) == Vec2{0.0F, 360.0F}); // bottom-left
    CHECK(uiToWindow(settings, screen, Vec2{640.0F, 360.0F}) == Vec2{640.0F, 0.0F});
    const Vec2 window{100.0F, 50.0F};
    const Vec2 back = uiToWindow(settings, screen, windowToUi(settings, screen, window));
    CHECK(back.x == Approx(window.x));
    CHECK(back.y == Approx(window.y));
    CHECK(uiToWindow(settings, UiScreen{}, Vec2{1.0F}) == Vec2{0.0F});
}
