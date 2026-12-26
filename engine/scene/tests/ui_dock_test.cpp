// Docking (#1038): the layout of a window's panels as a tree of splits and areas of tabs. Every way a panel
// moves is tested here, with the shapes of the tree it leaves, because the editor's panels move by these.

#include <teserra/scene/ui_dock.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

using Panels = std::vector<std::string>;

const DockLayout::Node& nodeOf(const DockLayout& layout, DockLayout::NodeId id) {
    const DockLayout::Node* found = layout.node(id);
    REQUIRE(found != nullptr);
    return *found;
}

DockLayout::NodeId areaOf(const DockLayout& layout, std::string_view panel) {
    const std::optional<DockLayout::NodeId> area = layout.areaOf(panel);
    REQUIRE(area.has_value());
    return area.value_or(DockLayout::NodeId{0});
}

// Every node's parent names it as a child, and the root has none: the tree is whole.
void checkTree(const DockLayout& layout) {
    CHECK_FALSE(nodeOf(layout, layout.root()).parent.has_value());
    for (const DockLayout::NodeId id : layout.nodes()) {
        const DockLayout::Node& node = nodeOf(layout, id);
        if (node.kind == DockLayout::Kind::Split) {
            CHECK(nodeOf(layout, node.first).parent == id);
            CHECK(nodeOf(layout, node.second).parent == id);
        } else {
            CHECK((node.panels.empty() ? node.active == 0 : node.active < node.panels.size()));
            CHECK((!node.panels.empty() || id == layout.root())); // only the root area can be empty
        }
    }
}

// The editor's default: outliner on the left, inspector on the right, console under the viewport.
DockLayout editorLayout() {
    DockLayout layout({"viewport"});
    REQUIRE(layout.dockBeside("outliner", areaOf(layout, "viewport"), DockSide::Left, 0.2F));
    REQUIRE(layout.dockBeside("inspector", areaOf(layout, "viewport"), DockSide::Right, 0.25F));
    REQUIRE(layout.dockBeside("console", areaOf(layout, "viewport"), DockSide::Bottom, 0.3F));
    checkTree(layout);
    return layout;
}

} // namespace

TEST_CASE("DockLayout: one area of tabs, without duplicates or empty names", "[scene][ui][dock]") {
    const DockLayout layout({"a", "b", "a", "", "c"});
    const DockLayout::Node& root = nodeOf(layout, layout.root());
    CHECK(root.kind == DockLayout::Kind::Area);
    CHECK(root.panels == Panels{"a", "b", "c"});
    CHECK(root.active == 0);
    CHECK(layout.contains("b"));
    CHECK_FALSE(layout.contains("z"));
    CHECK(DockLayout{}.panels().empty());
    checkTree(layout);
}

TEST_CASE("DockLayout: a panel docked beside an area splits it on that side", "[scene][ui][dock]") {
    DockLayout layout({"viewport"});
    const DockLayout::NodeId viewport = areaOf(layout, "viewport");
    REQUIRE(layout.dockBeside("outliner", viewport, DockSide::Left, 0.2F));
    const DockLayout::Node& root = nodeOf(layout, layout.root());
    REQUIRE(root.kind == DockLayout::Kind::Split);
    CHECK(root.horizontal);
    CHECK(root.fraction == Approx(0.2F)); // the new panel's share, on the left: the first child
    CHECK(nodeOf(layout, root.first).panels == Panels{"outliner"});
    CHECK(root.second == viewport); // the area keeps its id

    // On the right or below, the new panel is the second child and the fraction is the area's share.
    REQUIRE(layout.dockBeside("console", viewport, DockSide::Bottom, 0.3F));
    const std::optional<DockLayout::NodeId> columnId = nodeOf(layout, viewport).parent;
    REQUIRE(columnId.has_value());
    const DockLayout::Node& column = nodeOf(layout, columnId.value_or(layout.root()));
    CHECK_FALSE(column.horizontal);
    CHECK(column.fraction == Approx(0.7F));
    CHECK(column.first == viewport);
    CHECK(nodeOf(layout, column.second).panels == Panels{"console"});
    CHECK(layout.panels() == Panels{"outliner", "viewport", "console"});
    checkTree(layout);
}

TEST_CASE("DockLayout: the inspector moves from the right to the left", "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    const DockLayout::NodeId outliner = areaOf(layout, "outliner");
    REQUIRE(layout.dockBeside("inspector", outliner, DockSide::Bottom, 0.5F));
    checkTree(layout);
    // The right column went with its last panel; the left column holds the outliner over the inspector.
    const std::optional<DockLayout::NodeId> column = nodeOf(layout, outliner).parent;
    REQUIRE(column.has_value());
    const DockLayout::Node& left = nodeOf(layout, column.value_or(layout.root()));
    CHECK_FALSE(left.horizontal);
    CHECK(nodeOf(layout, left.second).panels == Panels{"inspector"});
    CHECK(layout.panels() == Panels{"outliner", "inspector", "viewport", "console"});
    usize splits = 0;
    for (const DockLayout::NodeId id : layout.nodes()) {
        if (nodeOf(layout, id).kind == DockLayout::Kind::Split) {
            ++splits;
        }
    }
    CHECK(splits == 3); // four areas, three splits: none left over
}

TEST_CASE("DockLayout: tabs join another area, move along their own, and the shown tab follows",
          "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    const DockLayout::NodeId inspector = areaOf(layout, "inspector");
    REQUIRE(layout.dockTab("outliner", inspector));
    checkTree(layout);
    CHECK(nodeOf(layout, inspector).panels == Panels{"inspector", "outliner"});
    CHECK(nodeOf(layout, inspector).active == 1); // a tab dropped is shown
    CHECK(layout.areaOf("outliner") == inspector);

    REQUIRE(layout.dockTab("outliner", inspector, 0)); // along its own tabs: first
    CHECK(nodeOf(layout, inspector).panels == Panels{"outliner", "inspector"});
    CHECK(nodeOf(layout, inspector).active == 0);
    REQUIRE(layout.dockTab("console", inspector, 99)); // past the end: the end
    CHECK(nodeOf(layout, inspector).panels == Panels{"outliner", "inspector", "console"});

    REQUIRE(layout.activate("inspector"));
    CHECK(nodeOf(layout, inspector).active == 1);
    // Taking out the shown tab shows the one before it; taking out one before it keeps the same one shown.
    REQUIRE(layout.remove("inspector"));
    CHECK(nodeOf(layout, inspector).active == 0);
    REQUIRE(layout.activate("console"));
    REQUIRE(layout.remove("outliner"));
    CHECK(nodeOf(layout, inspector).panels == Panels{"console"});
    CHECK(nodeOf(layout, inspector).active == 0);
    checkTree(layout);
    CHECK_FALSE(layout.activate("outliner"));
}

TEST_CASE("DockLayout: the last panel of an area takes the area out, and its neighbor takes its room",
          "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    const DockLayout::NodeId viewport = areaOf(layout, "viewport");
    REQUIRE(layout.remove("console"));
    checkTree(layout);
    CHECK(layout.panels() == Panels{"outliner", "viewport", "inspector"});
    REQUIRE(layout.remove("outliner"));
    REQUIRE(layout.remove("inspector"));
    checkTree(layout);
    CHECK(layout.root() == viewport); // one area left: it is the root
    REQUIRE(layout.remove("viewport"));
    CHECK(nodeOf(layout, layout.root()).panels.empty()); // the root area stays, empty
    CHECK_FALSE(layout.remove("viewport"));
    // A panel docked in the empty root fills it again.
    REQUIRE(layout.dockTab("viewport", layout.root()));
    CHECK(layout.panels() == Panels{"viewport"});
}

TEST_CASE("DockLayout: what cannot be done changes nothing", "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    const std::string before = layout.write();
    const DockLayout::NodeId outliner = areaOf(layout, "outliner");
    CHECK_FALSE(layout.dockBeside("outliner", outliner, DockSide::Right)); // beside itself
    CHECK_FALSE(layout.dockTab("", outliner));
    CHECK_FALSE(layout.dockTab("x", 999));
    CHECK_FALSE(layout.dockTab("x", layout.root())); // the root is a split
    CHECK_FALSE(layout.dockBeside("x", layout.root(), DockSide::Left));
    CHECK_FALSE(layout.setFraction(outliner, 0.5F)); // an area
    CHECK(layout.write() == before);

    // A panel beside its own area of several tabs leaves them for a new area.
    REQUIRE(layout.dockTab("console", outliner));
    REQUIRE(layout.dockBeside("console", outliner, DockSide::Top, 0.4F));
    CHECK(nodeOf(layout, outliner).panels == Panels{"outliner"});
    checkTree(layout);
}

TEST_CASE("DockLayout: fractions stay between 0 and 1", "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    const DockLayout::NodeId split = layout.root();
    REQUIRE(layout.setFraction(split, 1.5F));
    CHECK(nodeOf(layout, split).fraction == 1.0F);
    REQUIRE(layout.setFraction(split, -1.0F));
    CHECK(nodeOf(layout, split).fraction == 0.0F);
    REQUIRE(layout.setFraction(split, std::numeric_limits<f32>::quiet_NaN()));
    CHECK(nodeOf(layout, split).fraction == 0.5F);
}

TEST_CASE("DockLayout: written as text and read back the same", "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    REQUIRE(layout.dockTab("assets", areaOf(layout, "console")));
    REQUIRE(layout.activate("console"));
    REQUIRE(layout.setFraction(layout.root(), 0.15F));
    const std::string text = layout.write();
    const Result<DockLayout> back = DockLayout::read(text);
    REQUIRE(back.has_value());
    CHECK(back->sameAs(layout));
    CHECK(back->write() == text);
    checkTree(*back);
    DockLayout other = layout;
    REQUIRE(other.activate("assets"));
    CHECK_FALSE(other.sameAs(layout));
}

TEST_CASE("DockLayout: a written layout that is broken is refused, one that is untidy is tidied",
          "[scene][ui][dock]") {
    for (const char* text :
         {"not json", R"({"version": 2, "root": {"panels": []}})", R"({"root": {"panels": []}})",
          R"({"version": 1})", R"({"version": 1, "root": {"split": "diagonal"}})",
          R"({"version": 1, "root": {"split": "horizontal", "first": {"panels": ["a"]}}})",
          R"({"version": 1, "root": 3})"}) {
        INFO(text);
        const Result<DockLayout> read = DockLayout::read(text);
        REQUIRE_FALSE(read.has_value());
        CHECK(read.error().code == ErrorCode::InvalidData);
    }
    // Nested far too deep: refused, without running out of stack.
    std::string deep;
    for (int level = 0; level < 200; ++level) {
        deep += R"({"split": "vertical", "second": {"panels": ["x"]}, "first": )";
    }
    deep += R"({"panels": ["y"]})" + std::string(200, '}');
    CHECK_FALSE(DockLayout::read(R"({"version": 1, "root": )" + deep + "}").has_value());

    // A panel twice keeps its first place; an area left empty goes; an active tab out of range shows the
    // first.
    const Result<DockLayout> untidy = DockLayout::read(R"({"version": 1, "root": {"split": "horizontal",
        "fraction": 7, "first": {"panels": ["a", "b", "a"], "active": 9},
        "second": {"split": "vertical", "first": {"panels": ["b"]}, "second": {"panels": ["c"]}}}})");
    REQUIRE(untidy.has_value());
    checkTree(*untidy);
    CHECK(untidy->panels() == Panels{"a", "b", "c"});
    CHECK(nodeOf(*untidy, untidy->root()).fraction == 1.0F);
    CHECK(nodeOf(*untidy, areaOf(*untidy, "a")).active == 0);
}

TEST_CASE("DockLayout: keepOnly drops panels a program no longer has and adds the new ones",
          "[scene][ui][dock]") {
    DockLayout layout = editorLayout();
    REQUIRE(layout.activate("console"));
    const std::vector<std::string> known{"viewport", "outliner", "console", "profiler"};
    layout.keepOnly(known, "console");
    checkTree(layout);
    CHECK_FALSE(layout.contains("inspector"));
    CHECK(layout.areaOf("profiler") == layout.areaOf("console"));
    const DockLayout::Node& bottom = nodeOf(layout, areaOf(layout, "console"));
    CHECK(bottom.panels == Panels{"console", "profiler"});
    CHECK(bottom.active == 0); // a panel added this way is not shown over the one that was

    // Without the fallback panel, new ones go to the first area.
    DockLayout empty;
    empty.keepOnly(known, "missing");
    CHECK(empty.panels() == known);
}

TEST_CASE("DockLayout: a thousand moves of every kind keep the tree whole and every panel once",
          "[scene][ui][dock]") {
    const std::vector<std::string> all{"viewport", "outliner", "inspector", "console", "assets", "profiler"};
    DockLayout layout(all);
    u32 seed = 12345U;
    const auto next = [&seed](u32 below) {
        seed = (seed * 1664525U) + 1013904223U; // the same moves on every run
        return (seed >> 8U) % below;
    };
    for (int move = 0; move < 1000; ++move) {
        const std::string& panel = all[next(static_cast<u32>(all.size()))];
        const std::vector<DockLayout::NodeId> ids = layout.nodes();
        const DockLayout::NodeId target = ids[next(static_cast<u32>(ids.size()))];
        switch (next(5)) {
            case 0:
                static_cast<void>(layout.dockTab(panel, target, next(4)));
                break;
            case 1:
            case 2:
                static_cast<void>(layout.dockBeside(panel, target, static_cast<DockSide>(next(4)),
                                                    static_cast<f32>(next(100)) / 100.0F));
                break;
            case 3:
                static_cast<void>(layout.remove(panel));
                break;
            default:
                static_cast<void>(layout.activate(panel));
                break;
        }
        checkTree(layout);
        // Each panel at most once, and none but the known ones.
        std::vector<std::string> now = layout.panels();
        std::ranges::sort(now);
        CHECK(std::ranges::adjacent_find(now) == now.end());
        for (const std::string& name : now) {
            CHECK(std::ranges::find(all, name) != all.end());
        }
        // Every state reads back as it was written.
        const Result<DockLayout> back = DockLayout::read(layout.write());
        REQUIRE(back.has_value());
        CHECK(back->sameAs(layout));
    }
    // Whatever the moves did, keepOnly brings every panel back.
    layout.keepOnly(all);
    std::vector<std::string> now = layout.panels();
    std::ranges::sort(now);
    std::vector<std::string> sorted = all;
    std::ranges::sort(sorted);
    CHECK(now == sorted);
}

// ---- the dock on the screen
// ---------------------------------------------------------------------------------

namespace {

// A dock 1000 by 600 at the origin of a 1280 by 720 screen, with the editor's panels in its default layout.
struct DockFixture {
    DockFixture() {
        level.world().resource<UiScreen>() = {.outputSize = {1280, 720}, .windowSize = {1280, 720}};
        dock = level.spawn();
        level.add<UiRect>(dock, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {1000.0F, 600.0F}));
        level.add<UiDock>(dock, UiDock{.layout = editorLayout()});
        for (const char* id : {"viewport", "outliner", "inspector", "console", "assets"}) {
            const ecs::Entity panel = level.spawn();
            level.add<UiRect>(panel, UiRect::filled());
            level.add<UiDockPanel>(panel, UiDockPanel{.id = id, .title = std::string("Title of ") + id});
            panels.emplace_back(id, panel);
        }
        settle();
    }

    // Frames until the pieces are built and laid out: the input of the frame, then the layout.
    void frame() {
        level.run(ecs::Phase::PreUpdate);
        level.world().resource<ecs::Events<UiDockChanged>>().read(
            cursor, [this](const UiDockChanged&) { ++changes; });
        UiScreen& screen = level.world().resource<UiScreen>();
        screen.mousePressed = screen.mouseReleased = false;
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
    }
    void settle() {
        for (int step = 0; step < 3; ++step) {
            frame();
        }
    }

    UiDock& state() { return level.world().get<UiDock>(dock); }
    ecs::Entity panel(std::string_view id) {
        ecs::Entity found;
        for (const auto& [name, entity] : panels) {
            if (name == id) {
                found = entity;
            }
        }
        REQUIRE_FALSE(found.isNull());
        return found;
    }
    Rect rectOf(ecs::Entity entity) { return level.world().get<UiResolved>(entity).rect; }
    bool shows(std::string_view id) {
        const UiResolved& resolved = level.world().get<UiResolved>(panel(id));
        return resolved.visible;
    }
    ecs::Entity tab(std::string_view id) {
        ecs::Entity found;
        level.world().view<const UiDockTab>().each([&](ecs::Entity entity, const UiDockTab& tab) {
            if (tab.panel == id) {
                found = entity;
            }
        });
        REQUIRE_FALSE(found.isNull());
        return found;
    }
    // The zone of the area that holds `panel`, on `side` (nothing: the middle).
    ecs::Entity zone(std::string_view panel, std::optional<DockSide> side) {
        const DockLayout::NodeId area = areaOf(state().layout, panel);
        ecs::Entity found;
        level.world().view<const UiDockZone>().each([&](ecs::Entity entity, const UiDockZone& zone) {
            if (zone.area == area && zone.side == side && !level.world().has<UiContainer>(entity)) {
                found = entity;
            }
        });
        REQUIRE_FALSE(found.isNull());
        return found;
    }
    Vec2 middleOf(ecs::Entity entity) {
        const Rect rect = rectOf(entity);
        return rect.position + (rect.size * 0.5F);
    }
    void mouse(Vec2 ui) { level.world().resource<UiScreen>().mousePosition = {ui.x, 720.0F - ui.y}; }
    void press() {
        UiScreen& screen = level.world().resource<UiScreen>();
        screen.mousePressed = true;
        screen.mouseDown = true;
        frame();
    }
    void release() {
        UiScreen& screen = level.world().resource<UiScreen>();
        screen.mouseDown = false;
        screen.mouseReleased = true;
        frame();
    }
    // Drags the tab of `panel` and lets go at `to`, as the player does.
    void dragTab(std::string_view panelId, Vec2 to) {
        const Vec2 from = middleOf(tab(panelId));
        mouse(from);
        frame();
        press();
        mouse(from + Vec2{20.0F, -20.0F}); // past the drag threshold
        frame();
        mouse(to);
        frame();
        release();
        settle();
    }

    Scene level{"dock"};
    ecs::Entity dock{};
    std::vector<std::pair<std::string, ecs::Entity>> panels;
    ecs::EventCursor cursor;
    int changes = 0;
};

} // namespace

TEST_CASE("UiDock: the panels fill their areas as the layout shares the dock", "[scene][ui][dock]") {
    DockFixture fixture;
    // The outliner takes a fifth of the width, under its row of tabs.
    const Rect outliner = fixture.rectOf(fixture.panel("outliner"));
    CHECK(outliner.position.x == Approx(0.0F).margin(0.01F));
    CHECK(outliner.size.x == Approx((1000.0F - 4.0F) * 0.2F).margin(0.5F));
    CHECK(outliner.size.y == Approx(600.0F - 26.0F).margin(0.5F));
    // The inspector is on the right, the console under the viewport.
    const Rect inspector = fixture.rectOf(fixture.panel("inspector"));
    CHECK(inspector.position.x + inspector.size.x == Approx(1000.0F).margin(0.5F));
    const Rect viewport = fixture.rectOf(fixture.panel("viewport"));
    const Rect console = fixture.rectOf(fixture.panel("console"));
    CHECK(console.position.y + console.size.y < viewport.position.y);
    CHECK(viewport.position.x > outliner.position.x + outliner.size.x);
    CHECK(viewport.position.x + viewport.size.x < inspector.position.x);
    for (const char* id : {"viewport", "outliner", "inspector", "console"}) {
        CHECK(fixture.shows(id));
    }
    // A panel the layout does not hold is left alone.
    CHECK(fixture.level.world().tryGet<Parent>(fixture.panel("assets")) == nullptr);
    CHECK(fixture.level.world().get<Text>(fixture.tab("console")).text == "Title of console");
}

TEST_CASE("UiDock: a tab dropped in the middle of an area joins its tabs, and a click shows it",
          "[scene][ui][dock]") {
    DockFixture fixture;
    fixture.dragTab("inspector", fixture.middleOf(fixture.zone("console", std::nullopt)));
    const DockLayout& layout = fixture.state().layout;
    CHECK(layout.areaOf("inspector") == layout.areaOf("console"));
    CHECK(fixture.changes == 1);
    // The right column went: the viewport and the console now reach the right edge of the dock.
    const Rect viewport = fixture.rectOf(fixture.panel("viewport"));
    CHECK(viewport.position.x + viewport.size.x == Approx(1000.0F).margin(0.5F));
    CHECK(fixture.shows("inspector")); // a dropped tab is shown
    CHECK_FALSE(fixture.shows("console"));
    CHECK(fixture.level.world().get<UiToggle>(fixture.tab("inspector")).on);
    CHECK_FALSE(fixture.level.world().get<UiToggle>(fixture.tab("console")).on);

    // A click on the console's tab shows it again.
    fixture.mouse(fixture.middleOf(fixture.tab("console")));
    fixture.frame();
    fixture.press();
    fixture.release();
    fixture.settle();
    CHECK(fixture.shows("console"));
    CHECK_FALSE(fixture.shows("inspector"));
    CHECK(fixture.changes == 2);
}

TEST_CASE("UiDock: a line along the top of the shown tab of each area, and of no other tab",
          "[scene][ui][dock]") {
    DockFixture fixture;
    ecs::World& world = fixture.level.world();
    // The line of a tab, a UiToggleMark of it, with its theme class.
    const auto markOf = [&](ecs::Entity tab) {
        ecs::Entity found;
        world.view<const UiToggleMark>().each([&](ecs::Entity entity, const UiToggleMark& mark) {
            if (mark.toggle == tab) {
                found = entity;
            }
        });
        REQUIRE_FALSE(found.isNull());
        CHECK(world.get<UiStyle>(found).styleClass == "dock.tab.mark");
        return found;
    };
    fixture.dragTab("inspector", fixture.middleOf(fixture.zone("console", std::nullopt)));
    const ecs::Entity shown = markOf(fixture.tab("inspector"));
    const ecs::Entity hidden = markOf(fixture.tab("console"));
    CHECK(world.get<UiResolved>(shown).visible);
    CHECK_FALSE(world.get<UiResolved>(hidden).visible);
    const Rect line = fixture.rectOf(shown);
    const Rect tab = fixture.rectOf(fixture.tab("inspector"));
    CHECK(line.size.y == Approx(2.0F));
    CHECK(line.position.y + line.size.y == Approx(tab.position.y + tab.size.y)); // at its top, y up
}

TEST_CASE("UiDock: with closable tabs, a tab's x takes its panel out of the layout and hides it",
          "[scene][ui][dock]") {
    DockFixture fixture;
    ecs::World& world = fixture.level.world();
    const auto closeOf = [&](std::string_view panel) {
        ecs::Entity found;
        world.view<const UiDockClose>().each([&](ecs::Entity entity, const UiDockClose& close) {
            if (close.panel == panel) {
                found = entity;
            }
        });
        return found;
    };
    CHECK(closeOf("console").isNull()); // not closable by default

    world.get<UiDock>(fixture.dock).closableTabs = true;
    ++world.get<UiDock>(fixture.dock).revision;
    fixture.settle();
    const ecs::Entity close = closeOf("console");
    REQUIRE_FALSE(close.isNull());
    CHECK(world.get<UiStyle>(close).styleClass == "dock.tab.close");
    CHECK(world.get<Text>(close).text == "x");
    const int before = fixture.changes;
    fixture.mouse(fixture.middleOf(close));
    fixture.frame();
    fixture.press();
    fixture.release();
    fixture.settle();
    CHECK_FALSE(fixture.state().layout.contains("console"));
    CHECK(fixture.changes == before + 1);
    CHECK(fixture.state().layout.contains("inspector")); // the others stay
    CHECK(world.isAlive(fixture.panel("console")));
    CHECK_FALSE(world.get<UiResolved>(fixture.panel("console")).visible);
    CHECK(fixture.shows("viewport"));
}

TEST_CASE("UiDock: a tab dropped near an edge splits that area, and the inspector moves to the left",
          "[scene][ui][dock]") {
    DockFixture fixture;
    fixture.dragTab("inspector", fixture.middleOf(fixture.zone("outliner", DockSide::Bottom)));
    const DockLayout& layout = fixture.state().layout;
    REQUIRE(layout.areaOf("inspector") != layout.areaOf("outliner"));
    const Rect outliner = fixture.rectOf(fixture.panel("outliner"));
    const Rect inspector = fixture.rectOf(fixture.panel("inspector"));
    CHECK(inspector.position.x == Approx(outliner.position.x).margin(0.5F)); // the left column
    CHECK(inspector.position.y + inspector.size.y < outliner.position.y);    // under the outliner
    CHECK(fixture.shows("inspector"));
    CHECK(fixture.shows("outliner"));
    const Rect viewport = fixture.rectOf(fixture.panel("viewport"));
    CHECK(viewport.position.x + viewport.size.x == Approx(1000.0F).margin(0.5F));
}

TEST_CASE("UiDock: the drop zones show only while a tab is dragged, and a drop elsewhere changes nothing",
          "[scene][ui][dock]") {
    DockFixture fixture;
    const ecs::Entity left = fixture.zone("viewport", DockSide::Left);
    CHECK_FALSE(fixture.level.world().get<UiRect>(left).visible);
    const std::string before = fixture.state().layout.write();
    const Vec2 from = fixture.middleOf(fixture.tab("console"));
    fixture.mouse(from);
    fixture.frame();
    fixture.press();
    fixture.mouse(from + Vec2{20.0F, -20.0F});
    fixture.frame();
    CHECK(fixture.level.world().get<UiRect>(left).visible);
    CHECK(fixture.level.world().get<UiRect>(fixture.state().ghost).visible);
    CHECK(fixture.level.world().get<Text>(fixture.state().ghost).text == "Title of console");
    fixture.mouse({1200.0F, 700.0F}); // outside the dock
    fixture.frame();
    fixture.release();
    fixture.settle();
    CHECK(fixture.state().layout.write() == before);
    CHECK(fixture.changes == 0);
    CHECK_FALSE(fixture.level.world().get<UiRect>(fixture.zone("viewport", DockSide::Left)).visible);
}

TEST_CASE("UiDock: dragging a splitter changes the layout, and letting go of it is a change",
          "[scene][ui][dock]") {
    DockFixture fixture;
    ecs::Entity bar;
    fixture.level.world().view<const UiDockBar>().each([&](ecs::Entity entity, const UiDockBar& part) {
        if (part.split == fixture.state().layout.root()) {
            bar = entity;
        }
    });
    REQUIRE_FALSE(bar.isNull());
    const Vec2 from = fixture.middleOf(bar);
    fixture.mouse(from);
    fixture.frame();
    fixture.press();
    fixture.mouse(from + Vec2{100.0F, 0.0F});
    fixture.frame();
    const f32 fraction = fixture.state().layout.node(fixture.state().layout.root())->fraction;
    CHECK(fraction == Approx(0.2F + (100.0F / 996.0F)).margin(0.01F));
    CHECK(fixture.changes == 0);
    fixture.release();
    CHECK(fixture.changes == 1);
    fixture.settle();
    CHECK(fixture.rectOf(fixture.panel("outliner")).size.x == Approx(996.0F * fraction).margin(1.0F));
}

TEST_CASE("UiDock: a layout set from code is built again, and the panels follow", "[scene][ui][dock]") {
    DockFixture fixture;
    UiDock& dock = fixture.state();
    dock.layout = DockLayout({"assets", "viewport"});
    ++dock.revision;
    fixture.settle();
    CHECK(fixture.shows("assets"));
    CHECK_FALSE(fixture.shows("viewport"));
    const Rect assets = fixture.rectOf(fixture.panel("assets"));
    CHECK(assets.size.x == Approx(1000.0F).margin(0.5F));
    // The panels the new layout leaves out stay alive, out of the dock, and the old pieces are gone.
    CHECK(fixture.level.world().isAlive(fixture.panel("outliner")));
    CHECK(fixture.level.world().tryGet<Parent>(fixture.panel("outliner")) == nullptr);
    usize tabs = 0;
    fixture.level.world().view<const UiDockTab>().each([&](ecs::Entity, const UiDockTab&) { ++tabs; });
    CHECK(tabs == 2);
}

TEST_CASE("UiDock: a steady frame of a dock, and of a scene without one, allocates nothing",
          "[scene][ui][dock][allocation]") {
    DockFixture fixture;
    fixture.dragTab("console", fixture.middleOf(fixture.tab("viewport"))); // the lists have held a drop once
    fixture.mouse(fixture.middleOf(fixture.tab("console")));
    fixture.frame();
    fixture.press();
    fixture.release();
    fixture.settle();
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PreUpdate);
    CHECK(counter.count() == 0);

    Scene empty{"empty"};
    empty.run(ecs::Phase::PreUpdate);
    const test::AllocationCounter quiet;
    empty.run(ecs::Phase::PreUpdate);
    CHECK(quiet.count() == 0);
}
