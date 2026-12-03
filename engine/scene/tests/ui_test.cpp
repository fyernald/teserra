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
