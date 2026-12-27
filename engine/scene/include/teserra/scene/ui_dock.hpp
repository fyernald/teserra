#pragma once

// Docking (docs/architecture/ui.md#docking, #1038, ADR-0051): how a window's panels share it. A DockLayout is
// a tree whose inner nodes split their room between two children, side by side or one above the other, and
// whose leaves are areas that hold panels as tabs, one of them shown. Panels are named by an id that the
// program chooses. The layout moves a panel to another area's tabs, or beside an area by splitting it, takes
// out areas that lose their last panel, and is written as text and read back. It is plain data with no
// entities: a UiDock builds the rects of its splits, splitters and tabs from it, and changes it when the
// player drags a tab or a splitter.
//
//   scene::DockLayout layout({"viewport"});
//   layout.dockBeside("outliner", layout.areaOf("viewport").value(), scene::DockSide::Left, 0.2F);
//   layout.dockTab("console", layout.areaOf("viewport").value());   // a tab next to the viewport
//   const std::string saved = layout.write();

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::ecs {
class SystemContext;
} // namespace teserra::ecs

namespace teserra::scene {

/// A side of a dock area, where a panel dropped there goes.
enum class DockSide : u8 {
    Left,
    Right,
    Top,
    Bottom
};

/// The panels of a window as a tree of splits and areas of tabs. A layout always has a root; an empty
/// layout's root is an area with no panels. Each panel id is in at most one area, at most once.
class DockLayout {
public:
    /// A node of the tree, by its index; ids of nodes that are taken out may be given to new ones.
    using NodeId = u32;

    /// What a node is.
    enum class Kind : u8 {
        /// A leaf: panels as tabs.
        Area,
        /// Two children sharing the room.
        Split
    };

    /// One node: an area or a split.
    struct Node {
        /// Whether it is an area or a split.
        Kind kind = Kind::Area;
        /// The split that holds it; none for the root.
        std::optional<NodeId> parent{};
        /// An area's panels, in the order of their tabs.
        std::vector<std::string> panels{};
        /// An area's shown panel: an index into `panels` (0 when there are none).
        usize active = 0;
        /// A split's children side by side (true) or one above the other (false).
        bool horizontal = true;
        /// The share of a split's room that its first child takes, from 0 to 1.
        f32 fraction = 0.5F;
        /// A split's first child: the left one, or the top one.
        NodeId first = 0;
        /// A split's second child.
        NodeId second = 0;
    };

    /// A layout of one area holding `panels` as tabs, the first shown; duplicates and empty ids are dropped.
    explicit DockLayout(std::span<const std::string> panels = {});
    /// The same, from a list written in place.
    DockLayout(std::initializer_list<std::string> panels);

    /// The root node.
    [[nodiscard]] NodeId root() const noexcept { return m_root; }
    /// The node `id`, or nullptr when there is none.
    [[nodiscard]] const Node* node(NodeId id) const noexcept;
    /// The ids of every node of the tree, parents before their children, first children before second ones.
    [[nodiscard]] std::vector<NodeId> nodes() const;
    /// The area that holds `panel`, or nothing.
    [[nodiscard]] std::optional<NodeId> areaOf(std::string_view panel) const noexcept;
    /// Whether some area holds `panel`.
    [[nodiscard]] bool contains(std::string_view panel) const noexcept { return areaOf(panel).has_value(); }
    /// Every panel, area after area in the order of nodes().
    [[nodiscard]] std::vector<std::string> panels() const;

    /// Puts `panel` in the tabs of `area` at `index` (at the end when it is past the end), shown, taking it
    /// out of where it was first: a tab dropped on another area's tabs, or moved along its own. Returns
    /// false, changing nothing, when `area` is not an area or `panel` is empty.
    bool dockTab(std::string_view panel, NodeId area, std::optional<usize> index = std::nullopt);
    /// Splits `area`: a new area holding `panel` goes on `side` of it, taking `fraction` of the room, and
    /// `area` keeps the rest; `panel` is taken out of where it was first. Returns false, changing nothing,
    /// when `area` is not an area, `panel` is empty, or `panel` is the only panel of `area` (it would go
    /// beside itself).
    bool dockBeside(std::string_view panel, NodeId area, DockSide side, f32 fraction = 0.5F);
    /// Takes `panel` out of its area. An area left with no panels goes, and its split's other child takes
    /// the split's place; the root area stays, empty. Returns whether the panel was there.
    bool remove(std::string_view panel);
    /// Shows `panel` in its area. Returns whether the panel is there.
    bool activate(std::string_view panel);
    /// Sets the share of `split`'s room that its first child takes, kept between 0 and 1. Returns false when
    /// `split` is not a split.
    bool setFraction(NodeId split, f32 fraction);

    /// Keeps the panels of `known` only, dropping the others, and puts each of `known` that the layout does
    /// not hold in the tabs of the area of `fallback` (or of the first area when `fallback` is not there):
    /// after reading a layout saved by another version of a program, whose panels are not the same.
    void keepOnly(std::span<const std::string> known, std::string_view fallback = {});

    /// The layout as JSON text, which read() reads back.
    [[nodiscard]] std::string write() const;
    /// A layout from the text of write().
    ///
    /// Errors: InvalidData (not JSON, a newer version, or a node that is neither an area nor a split with two
    /// children, which names where it is).
    [[nodiscard]] static Result<DockLayout> read(std::string_view text);

    /// Whether two layouts have the same tree, panels, shown tabs and fractions, whatever their node ids.
    [[nodiscard]] bool sameAs(const DockLayout& other) const;

private:
    struct Slot {
        Node node;
        bool used = false;
    };

    NodeId addNode(Node node);
    void freeNode(NodeId id) noexcept;
    Node& at(NodeId id) noexcept { return m_slots[id].node; }
    [[nodiscard]] const Node& at(NodeId id) const noexcept { return m_slots[id].node; }
    [[nodiscard]] bool isArea(NodeId id) const noexcept;
    void takeOut(std::string_view panel);
    void collapse(NodeId area);
    void replaceChild(std::optional<NodeId> parent, NodeId from, NodeId to) noexcept;

    std::vector<Slot> m_slots;
    NodeId m_root = 0;
};

/// Panels docked in a rect (docs/architecture/ui.md#docking, #1038): the dock builds the splits of its layout
/// as containers with a UiSplitter between their children, and each area as a row of tabs over the panel that
/// is shown. A tab is a button that a click shows and a drag moves: dropped on another area's tabs or in the
/// middle of an area it joins its tabs, dropped near an edge of an area it splits the area there. Each panel
/// is an entity with a UiRect and a UiDockPanel; the dock makes it a child of its area and shows only the
/// shown tab's panel. Needs a UiRect, which the dock fills. The pieces it makes take their look from the
/// theme classes "dock.area", "dock.tabs", "dock.tab", "dock.tab.mark", "dock.tab.close", "dock.bar",
/// "dock.zone" and "dock.ghost".
struct UiDock {
    /// Where the panels are. Change it from code and add 1 to `revision` for the dock to build it again.
    DockLayout layout{};
    /// Moves on with every change of the layout, by the player or the game.
    u32 revision = 0;
    /// The height of a row of tabs, in UI units.
    f32 tabHeight = 26.0F;
    /// The width of a tab.
    f32 tabWidth = 112.0F;
    /// The thickness of a splitter's bar.
    f32 barSize = 4.0F;
    /// The smallest size of a pane along a split.
    f32 minPane = 48.0F;
    /// The share of an area, from each edge, where a dropped tab splits it instead of joining its tabs.
    f32 edgeShare = 0.25F;
    /// The share of the area that a tab dropped at its edge gets.
    f32 dropShare = 0.5F;
    /// The size of the text of a tab.
    f32 textSize = 14.0F;
    /// The thickness of the line along the top of the shown tab ("dock.tab.mark", a UiToggleMark of its
    /// tab), in UI units.
    f32 markHeight = 2.0F;
    /// How far that line stays from each side of its tab.
    f32 markInset = 4.0F;
    /// Whether each tab has a button at its right end ("dock.tab.close", a UiDockClose) that takes its panel
    /// out of the layout, as a change of it (UiDockChanged): the panel is hidden, alive, until the program
    /// docks it again.
    bool closableTabs = false;
    /// What that button shows, such as a glyph of an icon font that its theme class sets.
    std::string closeText = "x";
    /// Written by the dock system: the revision that its pieces show.
    u32 built = ~0U;
    /// Written by the dock system: the pieces it made, destroyed when it builds again.
    std::vector<ecs::Entity> pieces{};
    /// Written by the dock system: the rect that follows the mouse while a tab is dragged.
    ecs::Entity ghost{};
    /// Written by the dock system: one of its splitters is being dragged.
    bool resizing = false;
};

/// A panel that a UiDock places: on an entity with a UiRect, which the dock makes fill its area.
struct UiDockPanel {
    /// The id the dock's layout names it by.
    std::string id;
    /// What its tab shows.
    std::string title;
};

/// A tab of a UiDock, made by the dock system.
struct UiDockTab {
    /// The dock.
    ecs::Entity dock{};
    /// The panel it shows.
    std::string panel;
};

/// The button that closes a tab of a UiDock (UiDock::closableTabs), made by the dock system.
struct UiDockClose {
    /// The dock.
    ecs::Entity dock{};
    /// The panel it takes out of the layout.
    std::string panel;
};

/// Where a dragged tab can be dropped in a UiDock, made by the dock system: the tabs or the middle of an
/// area, or near one of its edges.
struct UiDockZone {
    /// The dock.
    ecs::Entity dock{};
    /// The area of the dock's layout.
    DockLayout::NodeId area = 0;
    /// The edge, or nothing for the tabs and the middle.
    std::optional<DockSide> side{};
};

/// The bar between the two children of a split of a UiDock, made by the dock system with a UiSplitter.
struct UiDockBar {
    /// The dock.
    ecs::Entity dock{};
    /// The split of the dock's layout.
    DockLayout::NodeId split = 0;
};

/// Sent when the player changes a dock's layout: a tab moved or shown, or a splitter let go. A program
/// saves the layout then.
struct UiDockChanged {
    /// The dock.
    ecs::Entity dock{};
};

/// What the dock system keeps from frame to frame, a resource: its lists, so that a steady frame allocates
/// nothing.
struct UiDockState {
    /// A tab dropped on a zone.
    struct Drop {
        /// The dock.
        ecs::Entity dock{};
        /// The tab's panel.
        std::string panel;
        /// The area of the zone.
        DockLayout::NodeId area = 0;
        /// The side of the area, or none for its row of tabs.
        std::optional<DockSide> side;
    };
    /// The tabs dropped this frame.
    std::vector<Drop> drops;
    /// The tabs clicked this frame, with their docks.
    std::vector<std::pair<ecs::Entity, std::string>> shown;
    /// The tabs closed this frame, with their docks.
    std::vector<std::pair<ecs::Entity, std::string>> closed;
};

/// The bit of UiDraggable::kinds that a dock's tabs carry and its zones accept.
inline constexpr u32 kUiDockTabKind = 1U << 30U;

/// The name the dock system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiDockSystemName = "teserra.ui_docks";

/// Builds the pieces of every UiDock whose layout changed, applies the tabs dropped and clicked and the
/// splitters dragged to the layouts, shows each area's shown panel, and the drop zones while a tab is
/// dragged. Registered by Scene in PreUpdate, after the drag and splitter systems.
void uiDockSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::UiDock, "UiDock");
TESERRA_COMPONENT(teserra::scene::UiDockPanel, "UiDockPanel");
TESERRA_COMPONENT(teserra::scene::UiDockTab, "UiDockTab");
TESERRA_COMPONENT(teserra::scene::UiDockClose, "UiDockClose");
TESERRA_COMPONENT(teserra::scene::UiDockZone, "UiDockZone");
TESERRA_COMPONENT(teserra::scene::UiDockBar, "UiDockBar");
TESERRA_COMPONENT(teserra::scene::UiDockChanged, "UiDockChanged");
