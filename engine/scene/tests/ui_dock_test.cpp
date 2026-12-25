// Docking (#1038): the layout of a window's panels as a tree of splits and areas of tabs. Every way a panel
// moves is tested here, with the shapes of the tree it leaves, because the editor's panels move by these.

#include <teserra/scene/ui_dock.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <string>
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
        splits += nodeOf(layout, id).kind == DockLayout::Kind::Split ? 1 : 0;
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
