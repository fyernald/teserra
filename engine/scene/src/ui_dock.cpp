#include <teserra/scene/ui_dock.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <utility>

namespace teserra::scene {

namespace {

// How deep a written layout may nest: far more than any window has, little enough for the reader's stack.
constexpr usize kMaxDepth = 64;
constexpr i64 kVersion = 1;

f32 clampedFraction(f32 fraction) noexcept {
    return std::isfinite(fraction) ? std::clamp(fraction, 0.0F, 1.0F) : 0.5F;
}

} // namespace

DockLayout::DockLayout(std::span<const std::string> panels) {
    Node area;
    for (const std::string& panel : panels) {
        if (!panel.empty() && std::ranges::find(area.panels, panel) == area.panels.end()) {
            area.panels.push_back(panel);
        }
    }
    m_root = addNode(std::move(area));
}

DockLayout::DockLayout(std::initializer_list<std::string> panels)
    : DockLayout(std::span<const std::string>(panels.begin(), panels.size())) {
}

const DockLayout::Node* DockLayout::node(NodeId id) const noexcept {
    return id < m_slots.size() && m_slots[id].used ? &m_slots[id].node : nullptr;
}

std::vector<DockLayout::NodeId> DockLayout::nodes() const {
    std::vector<NodeId> order;
    std::vector<NodeId> pending{m_root};
    while (!pending.empty()) {
        const NodeId id = pending.back();
        pending.pop_back();
        order.push_back(id);
        const Node& current = at(id);
        if (current.kind == Kind::Split) {
            pending.push_back(current.second);
            pending.push_back(current.first);
        }
    }
    return order;
}

std::optional<DockLayout::NodeId> DockLayout::areaOf(std::string_view panel) const noexcept {
    for (usize index = 0; index < m_slots.size(); ++index) {
        const Slot& slot = m_slots[index];
        if (slot.used && slot.node.kind == Kind::Area &&
            std::ranges::find(slot.node.panels, panel) != slot.node.panels.end()) {
            return static_cast<NodeId>(index);
        }
    }
    return std::nullopt;
}

std::vector<std::string> DockLayout::panels() const {
    std::vector<std::string> all;
    for (const NodeId id : nodes()) {
        const Node& current = at(id);
        all.insert(all.end(), current.panels.begin(), current.panels.end());
    }
    return all;
}

bool DockLayout::isArea(NodeId id) const noexcept {
    const Node* found = node(id);
    return found != nullptr && found->kind == Kind::Area;
}

DockLayout::NodeId DockLayout::addNode(Node node) {
    for (usize index = 0; index < m_slots.size(); ++index) {
        if (!m_slots[index].used) {
            m_slots[index] = Slot{.node = std::move(node), .used = true};
            return static_cast<NodeId>(index);
        }
    }
    m_slots.push_back(Slot{.node = std::move(node), .used = true});
    return static_cast<NodeId>(m_slots.size() - 1);
}

void DockLayout::freeNode(NodeId id) noexcept {
    m_slots[id] = Slot{};
}

void DockLayout::replaceChild(std::optional<NodeId> parent, NodeId from, NodeId to) noexcept {
    if (!parent) {
        m_root = to;
        return;
    }
    Node& split = at(*parent);
    if (split.first == from) {
        split.first = to;
    } else if (split.second == from) {
        split.second = to;
    }
}

void DockLayout::collapse(NodeId area) {
    const std::optional<NodeId> parent = at(area).parent;
    if (!parent) {
        return; // the root area stays, empty
    }
    const Node split = at(*parent);
    const NodeId sibling = split.first == area ? split.second : split.first;
    at(sibling).parent = split.parent;
    replaceChild(split.parent, *parent, sibling);
    freeNode(area);
    freeNode(*parent);
}

void DockLayout::takeOut(std::string_view panel) {
    const std::optional<NodeId> area = areaOf(panel);
    if (!area) {
        return;
    }
    Node& holder = at(*area);
    const auto found = std::ranges::find(holder.panels, panel);
    const auto index = static_cast<usize>(found - holder.panels.begin());
    holder.panels.erase(found);
    // The shown tab stays the same panel; when that is the one taken out, the tab before it is shown.
    if (holder.active > index || (holder.active == index && holder.active > 0)) {
        --holder.active;
    }
    holder.active = std::min(holder.active, holder.panels.empty() ? usize{0} : holder.panels.size() - 1);
    if (holder.panels.empty()) {
        collapse(*area);
    }
}

bool DockLayout::dockTab(std::string_view panel, NodeId area, std::optional<usize> index) {
    if (panel.empty() || !isArea(area)) {
        return false;
    }
    std::vector<std::string>& tabs = at(area).panels;
    if (const auto found = std::ranges::find(tabs, panel); found != tabs.end()) {
        // Along its own tabs: no area changes.
        tabs.erase(found);
    } else {
        takeOut(panel); // never `area` itself, which does not hold it, so `area` stays
    }
    Node& target = at(area);
    const usize place = std::min(index.value_or(target.panels.size()), target.panels.size());
    target.panels.insert(target.panels.begin() + static_cast<std::ptrdiff_t>(place), std::string(panel));
    target.active = place;
    return true;
}

bool DockLayout::dockBeside(std::string_view panel, NodeId area, DockSide side, f32 fraction) {
    if (panel.empty() || !isArea(area)) {
        return false;
    }
    const std::vector<std::string>& tabs = at(area).panels;
    const bool here = std::ranges::find(tabs, panel) != tabs.end();
    if (here && tabs.size() == 1) {
        return false;
    }
    takeOut(panel); // keeps `area`: it has other panels, or does not hold this one
    const std::optional<NodeId> parent = at(area).parent;
    const bool before = side == DockSide::Left || side == DockSide::Top;
    const NodeId added = addNode(Node{.kind = Kind::Area, .panels = {std::string(panel)}});
    const f32 share = clampedFraction(fraction);
    const NodeId split = addNode(Node{.kind = Kind::Split,
                                      .parent = parent,
                                      .horizontal = side == DockSide::Left || side == DockSide::Right,
                                      .fraction = before ? share : 1.0F - share,
                                      .first = before ? added : area,
                                      .second = before ? area : added});
    replaceChild(parent, area, split);
    at(area).parent = split;
    at(added).parent = split;
    return true;
}

bool DockLayout::remove(std::string_view panel) {
    if (!contains(panel)) {
        return false;
    }
    takeOut(panel);
    return true;
}

bool DockLayout::activate(std::string_view panel) {
    const std::optional<NodeId> area = areaOf(panel);
    if (!area) {
        return false;
    }
    Node& holder = at(*area);
    holder.active = static_cast<usize>(std::ranges::find(holder.panels, panel) - holder.panels.begin());
    return true;
}

bool DockLayout::setFraction(NodeId split, f32 fraction) {
    const Node* found = node(split);
    if (found == nullptr || found->kind != Kind::Split) {
        return false;
    }
    at(split).fraction = clampedFraction(fraction);
    return true;
}

void DockLayout::keepOnly(std::span<const std::string> known, std::string_view fallback) {
    for (const std::string& panel : panels()) {
        if (std::ranges::find(known, panel) == known.end()) {
            takeOut(panel);
        }
    }
    std::optional<NodeId> area = fallback.empty() ? std::nullopt : areaOf(fallback);
    if (!area) {
        for (const NodeId id : nodes()) {
            if (at(id).kind == Kind::Area) {
                area = id;
                break;
            }
        }
    }
    if (!area) {
        return; // a tree always has an area; this keeps the compiler and the reader sure of it
    }
    for (const std::string& panel : known) {
        if (!panel.empty() && !contains(panel)) {
            at(*area).panels.push_back(panel); // added at the end, without changing the shown tab
        }
    }
}

std::string DockLayout::write() const {
    assets::JsonWriter json(2);
    const std::function<void(NodeId)> writeNode = [&](NodeId id) {
        const Node& current = at(id);
        json.beginObject();
        if (current.kind == Kind::Area) {
            json.key("panels").beginArray();
            for (const std::string& panel : current.panels) {
                json.string(panel);
            }
            json.endArray();
            json.key("active").integer(static_cast<i64>(current.active));
        } else {
            json.key("split").string(current.horizontal ? "horizontal" : "vertical");
            json.key("fraction").number(static_cast<f64>(current.fraction));
            json.key("first");
            writeNode(current.first);
            json.key("second");
            writeNode(current.second);
        }
        json.endObject();
    };
    json.beginObject();
    json.key("version").integer(kVersion);
    json.key("root");
    writeNode(m_root);
    json.endObject();
    return json.text();
}

Result<DockLayout> DockLayout::read(std::string_view text) {
    const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(text);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A dock layout is JSON: {}",
                    parsed.error().message);
    }
    const assets::JsonValue top = parsed->root();
    const std::optional<i64> version = top["version"].asInt();
    if (!version || *version < 1 || *version > kVersion) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A dock layout of version {} cannot be read",
                    version.value_or(0));
    }
    DockLayout layout;
    layout.m_slots.clear();
    std::vector<std::string> seen;
    // Reads `value` as a node under `parent` at `path`; areas left with no panels are taken out afterwards.
    const std::function<Result<NodeId>(assets::JsonValue, std::optional<NodeId>, const std::string&, usize)>
        readNode = [&](assets::JsonValue value, std::optional<NodeId> parent, const std::string& path,
                       usize depth) -> Result<NodeId> {
        if (depth > kMaxDepth) {
            return fail(ErrorCode::InvalidData, Module::Scene, "The dock layout nests deeper than {} at {}",
                        kMaxDepth, path);
        }
        if (!value.isObject()) {
            return fail(ErrorCode::InvalidData, Module::Scene, "The dock layout's {} is not an object", path);
        }
        if (const assets::JsonValue split = value["split"]; split.exists()) {
            const std::optional<std::string_view> axis = split.asString();
            if (!axis || (*axis != "horizontal" && *axis != "vertical")) {
                return fail(ErrorCode::InvalidData, Module::Scene,
                            "The dock layout's {}.split is neither \"horizontal\" nor \"vertical\"", path);
            }
            const NodeId id = layout.addNode(Node{
                .kind = Kind::Split,
                .parent = parent,
                .horizontal = *axis == "horizontal",
                .fraction = clampedFraction(static_cast<f32>(value["fraction"].asNumber().value_or(0.5)))});
            TESERRA_TRY_ASSIGN(const NodeId first, readNode(value["first"], id, path + ".first", depth + 1));
            TESERRA_TRY_ASSIGN(const NodeId second,
                               readNode(value["second"], id, path + ".second", depth + 1));
            layout.at(id).first = first;
            layout.at(id).second = second;
            return id;
        }
        const assets::JsonValue list = value["panels"];
        if (!list.isArray()) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "The dock layout's {} is neither an area with \"panels\" nor a \"split\"", path);
        }
        Node area{.kind = Kind::Area, .parent = parent};
        list.forEach([&](assets::JsonValue element) {
            const std::optional<std::string_view> panel = element.asString();
            if (panel && !panel->empty() && std::ranges::find(seen, *panel) == seen.end()) {
                seen.emplace_back(*panel);
                area.panels.emplace_back(*panel);
            }
        });
        const i64 active = value["active"].asInt().value_or(0);
        area.active =
            active > 0 && static_cast<usize>(active) < area.panels.size() ? static_cast<usize>(active) : 0;
        return layout.addNode(std::move(area));
    };
    TESERRA_TRY_ASSIGN(const NodeId root, readNode(top["root"], std::nullopt, "root", 0));
    layout.m_root = root;
    // Areas with no panels (written by hand, or every panel a duplicate) go, as they would have when emptied.
    for (bool again = true; again;) {
        again = false;
        for (const NodeId id : layout.nodes()) {
            if (layout.at(id).kind == Kind::Area && layout.at(id).panels.empty() && layout.at(id).parent) {
                layout.collapse(id);
                again = true;
                break;
            }
        }
    }
    return layout;
}

bool DockLayout::sameAs(const DockLayout& other) const {
    const std::function<bool(NodeId, NodeId)> same = [&](NodeId mine, NodeId theirs) {
        const Node& a = at(mine);
        const Node& b = other.at(theirs);
        if (a.kind != b.kind) {
            return false;
        }
        if (a.kind == Kind::Area) {
            return a.panels == b.panels && a.active == b.active;
        }
        return a.horizontal == b.horizontal && std::abs(a.fraction - b.fraction) < 1e-5F &&
               same(a.first, b.first) && same(a.second, b.second);
    };
    return same(m_root, other.m_root);
}

// ---- the dock's pieces ------------------------------------------------------------------------------------

namespace {

// The layers of the pieces over the dock: the tabs' ghost over everything, the drop zones over the panels.
constexpr i16 kZoneLayer = 100;
constexpr i16 kGhostLayer = 200;

// Builds the pieces of `dockEntity` from its layout through `commands`: every piece goes into
// `dock.pieces`, and each panel becomes a child of its area's content.
class DockBuilder {
public:
    DockBuilder(ecs::Commands& commands, ecs::Entity dockEntity, UiDock& dock,
                const std::unordered_map<std::string, std::pair<ecs::Entity, std::string>>& panels)
        : m_commands(commands), m_dockEntity(dockEntity), m_dock(dock), m_panels(panels) {}

    // `owners` holds the parent of each panel entity, to let go of the panels the new layout leaves out.
    void build(const std::unordered_map<std::string, ecs::Entity>& owners) {
        // A panel whose area goes would go with it (the transform system destroys the children of destroyed
        // entities): the panels the new layout leaves out are let go of first, the others move to new areas.
        for (const auto& [panel, entity] : m_panels) {
            const auto owner = owners.find(panel);
            if (owner != owners.end() &&
                std::ranges::find(m_dock.pieces, owner->second) != m_dock.pieces.end() &&
                !m_dock.layout.contains(panel)) {
                m_commands.remove<Parent>(entity.first);
            }
        }
        for (const ecs::Entity piece : m_dock.pieces) {
            m_commands.destroy(piece);
        }
        m_dock.pieces.clear();
        // The ghost first: the tabs name it.
        m_dock.ghost =
            piece(ecs::Entity{},
                  UiRect{.size = {m_dock.tabWidth, m_dock.tabHeight}, .layer = kGhostLayer, .visible = false},
                  "dock.ghost");
        m_commands.add<Text>(m_dock.ghost, Text{.text = {}, .size = m_dock.textSize});
        static_cast<void>(node(m_dock.layout.root(), m_dockEntity, UiRect::filled()));
        // A container places its children in the order of its Children, which the transform system would
        // otherwise make in the order it finds them: the pieces get theirs in the order they were made.
        for (auto& [parent, children] : m_children) {
            m_commands.add<Children>(parent, Children{.entities = std::move(children)});
        }
    }

private:
    // A piece with `rect` and the theme class `style`, a child of `parent` (none for a null one).
    ecs::Entity piece(ecs::Entity parent, const UiRect& rect, std::string style) {
        const ecs::Entity entity = m_commands.create();
        m_commands.add<UiRect>(entity, rect);
        m_commands.add<UiStyle>(entity, UiStyle{.styleClass = std::move(style)});
        m_commands.add<SpriteRenderer>(entity);
        if (!parent.isNull()) {
            attach(entity, parent);
        }
        m_dock.pieces.push_back(entity);
        return entity;
    }

    void attach(ecs::Entity child, ecs::Entity parent) {
        m_commands.set<Parent>(child, Parent{.entity = parent}); // a panel has one already
        if (parent != m_dockEntity) {
            m_children[parent].push_back(child); // the dock's own entity keeps the Children it has
        }
    }

    ecs::Entity node(DockLayout::NodeId id, ecs::Entity parent, const UiRect& rect) {
        const DockLayout::Node& current = *m_dock.layout.node(id);
        if (current.kind == DockLayout::Kind::Split) {
            const ecs::Entity entity = piece(parent, rect, "dock.split");
            m_commands.add<UiContainer>(
                entity,
                UiContainer{.kind = current.horizontal ? UiLayoutKind::Horizontal : UiLayoutKind::Vertical});
            const ecs::Entity first = node(current.first, entity, UiRect{.size = Vec2{0.0F}});
            const Vec2 barSize = current.horizontal ? Vec2{m_dock.barSize, 0.0F} : Vec2{0.0F, m_dock.barSize};
            const ecs::Entity bar = piece(entity, UiRect{.size = barSize}, "dock.bar");
            const ecs::Entity second = node(current.second, entity, UiRect{.size = Vec2{0.0F}});
            m_commands.add<UiButton>(bar);
            m_commands.add<UiSplitter>(bar, UiSplitter{.first = first,
                                                       .second = second,
                                                       .fraction = current.fraction,
                                                       .minFirst = m_dock.minPane,
                                                       .minSecond = m_dock.minPane});
            m_commands.add<UiDockBar>(bar, UiDockBar{.dock = m_dockEntity, .split = id});
            return entity;
        }
        const ecs::Entity area = piece(parent, rect, "dock.area");
        m_commands.add<UiContainer>(area, UiContainer{.kind = UiLayoutKind::Vertical});
        // The row of tabs, which is also where a tab dropped joins them.
        const ecs::Entity tabs =
            piece(area, UiRect{.size = {0.0F, m_dock.tabHeight}, .blocksInput = true}, "dock.tabs");
        m_commands.add<UiContainer>(tabs, UiContainer{.kind = UiLayoutKind::Horizontal, .spacing = 1.0F});
        zone(tabs, id, std::nullopt);
        for (const std::string& panel : current.panels) {
            const auto found = m_panels.find(panel);
            const std::string& title = found != m_panels.end() ? found->second.second : panel;
            const ecs::Entity tab =
                piece(tabs, UiRect{.size = {m_dock.tabWidth, m_dock.tabHeight}}, "dock.tab");
            m_commands.add<UiButton>(tab);
            m_commands.add<UiToggle>(tab);
            // The title in the middle of its tab.
            m_commands.add<Text>(tab, Text{.text = title,
                                           .size = m_dock.textSize,
                                           .align = renderer::TextAlign::Center,
                                           .pivot = Vec2{0.5F}});
            m_commands.add<UiDraggable>(tab, UiDraggable{.kinds = kUiDockTabKind, .ghost = m_dock.ghost});
            m_commands.add<UiDockTab>(tab, UiDockTab{.dock = m_dockEntity, .panel = panel});
            // A line along the top of the shown tab, which a theme colors (none draws nothing of its own).
            const ecs::Entity mark = piece(tab,
                                           UiRect{.anchorMin = Vec2{0.0F, 1.0F},
                                                  .anchorMax = Vec2{1.0F, 1.0F},
                                                  .pivot = Vec2{0.5F, 1.0F},
                                                  .size = Vec2{-2.0F * m_dock.markInset, m_dock.markHeight},
                                                  .visible = false},
                                           "dock.tab.mark");
            m_commands.add<UiToggleMark>(mark, UiToggleMark{.toggle = tab});
            if (m_dock.closableTabs) {
                // Its x at the right end, a button of its own over the tab, which takes the click.
                const f32 side = m_dock.tabHeight - 6.0F;
                const ecs::Entity close = piece(tab,
                                                UiRect{.anchorMin = Vec2{1.0F, 0.5F},
                                                       .anchorMax = Vec2{1.0F, 0.5F},
                                                       .pivot = Vec2{1.0F, 0.5F},
                                                       .position = Vec2{-3.0F, 0.0F},
                                                       .size = Vec2{side, side},
                                                       .blocksInput = true},
                                                "dock.tab.close");
                m_commands.add<UiButton>(close);
                m_commands.add<Text>(close, Text{.text = m_dock.closeText,
                                                 .size = m_dock.textSize,
                                                 .align = renderer::TextAlign::Center,
                                                 .pivot = Vec2{0.5F}});
                m_commands.add<UiDockClose>(close, UiDockClose{.dock = m_dockEntity, .panel = panel});
            }
        }
        // The panels fill the room under the tabs, the shown one visible.
        const ecs::Entity content = piece(area, UiRect{.size = Vec2{0.0F}}, "dock.content");
        m_commands.add<UiLayoutItem>(content, UiLayoutItem{.grow = 1.0F});
        for (const std::string& panel : current.panels) {
            if (const auto found = m_panels.find(panel); found != m_panels.end()) {
                attach(found->second.first, content);
            }
        }
        // The middle joins the tabs; the bands along the edges split the area there.
        const f32 edge = std::clamp(m_dock.edgeShare, 0.0F, 0.5F);
        const auto band = [&](Vec2 low, Vec2 high, std::optional<DockSide> side) {
            const ecs::Entity entity = piece(content,
                                             UiRect{.anchorMin = low,
                                                    .anchorMax = high,
                                                    .size = Vec2{0.0F},
                                                    .layer = kZoneLayer,
                                                    .visible = false},
                                             "dock.zone");
            zone(entity, id, side);
        };
        band({edge, edge}, {1.0F - edge, 1.0F - edge}, std::nullopt);
        band({0.0F, 0.0F}, {edge, 1.0F}, DockSide::Left);
        band({1.0F - edge, 0.0F}, {1.0F, 1.0F}, DockSide::Right);
        band({edge, 1.0F - edge}, {1.0F - edge, 1.0F}, DockSide::Top);
        band({edge, 0.0F}, {1.0F - edge, edge}, DockSide::Bottom);
        return area;
    }

    void zone(ecs::Entity entity, DockLayout::NodeId area, std::optional<DockSide> side) {
        m_commands.add<UiDropTarget>(entity, UiDropTarget{.accepts = kUiDockTabKind});
        m_commands.add<UiDockZone>(entity, UiDockZone{.dock = m_dockEntity, .area = area, .side = side});
    }

    ecs::Commands& m_commands;
    ecs::Entity m_dockEntity;
    UiDock& m_dock;
    const std::unordered_map<std::string, std::pair<ecs::Entity, std::string>>& m_panels;
    std::unordered_map<ecs::Entity, std::vector<ecs::Entity>> m_children;
};

} // namespace

void uiDockSystem(ecs::SystemContext& context) {
    // What the player did since the last frame: tabs dropped and clicked. The lists are kept from frame to
    // frame, so a steady frame allocates nothing.
    UiDockState& state = context.resource<UiDockState>();
    std::vector<UiDockState::Drop>& drops = state.drops;
    std::vector<std::pair<ecs::Entity, std::string>>& shown = state.shown;
    std::vector<std::pair<ecs::Entity, std::string>>& closed = state.closed;
    drops.clear();
    shown.clear();
    closed.clear();
    context.readEvents<UiDropped>([&](const UiDropped& dropped) {
        const UiDockTab* tab = context.tryGet<const UiDockTab>(dropped.entity);
        const UiDockZone* zone = context.tryGet<const UiDockZone>(dropped.target);
        if (tab != nullptr && zone != nullptr && tab->dock == zone->dock) {
            drops.push_back({.dock = tab->dock, .panel = tab->panel, .area = zone->area, .side = zone->side});
        }
    });
    context.readEvents<UiClicked>([&](const UiClicked& clicked) {
        if (const UiDockTab* tab = context.tryGet<const UiDockTab>(clicked.entity)) {
            shown.emplace_back(tab->dock, tab->panel);
        } else if (const UiDockClose* close = context.tryGet<const UiDockClose>(clicked.entity)) {
            closed.emplace_back(close->dock, close->panel);
        }
    });
    context.readEvents<UiDragStarted>([&](const UiDragStarted& started) {
        const UiDockTab* tab = context.tryGet<const UiDockTab>(started.entity);
        const UiDock* dock = tab != nullptr ? context.tryGet<const UiDock>(tab->dock) : nullptr;
        const Text* title = context.tryGet<const Text>(started.entity);
        if (Text* ghost = dock != nullptr ? context.tryGet<Text>(dock->ghost) : nullptr;
            ghost != nullptr && title != nullptr) {
            ghost->text = title->text;
        }
    });
    const UiDragState& drag = context.resource<const UiDragState>();
    const UiDockTab* dragged = drag.source.isNull() ? nullptr : context.tryGet<const UiDockTab>(drag.source);
    auto& changed = context.resource<ecs::Events<UiDockChanged>>();

    for (auto [entity, dock] : context.view<UiDock>()) {
        bool moved = false;
        for (const UiDockState::Drop& drop : drops) {
            if (drop.dock != entity) {
                continue;
            }
            const f32 share = std::clamp(dock.dropShare, 0.05F, 0.95F);
            moved = (drop.side ? dock.layout.dockBeside(drop.panel, drop.area, *drop.side, share)
                               : dock.layout.dockTab(drop.panel, drop.area)) ||
                    moved;
        }
        bool activated = false;
        for (const auto& [owner, panel] : shown) {
            activated = (owner == entity && dock.layout.activate(panel)) || activated;
        }
        for (const auto& [owner, panel] : closed) {
            moved = (owner == entity && dock.layout.remove(panel)) || moved;
        }
        // While a splitter is dragged the layout follows it; letting go of it is a change of the layout to
        // save.
        bool resizing = false;
        if (dock.built == dock.revision) {
            for (auto [bar, part, splitter] : context.view<const UiDockBar, const UiSplitter>()) {
                if (part.dock == entity) {
                    static_cast<void>(dock.layout.setFraction(part.split, splitter.fraction));
                    resizing = resizing || splitter.dragging;
                }
            }
        }
        const bool released = dock.resizing && !resizing;
        dock.resizing = resizing;
        if (moved) {
            ++dock.revision;
        }
        if (moved || activated || released) {
            changed.send({.dock = entity});
        }
        if (dock.built != dock.revision) {
            // The panels by id, with their titles and parents, only for a new layout's pieces.
            std::unordered_map<std::string, std::pair<ecs::Entity, std::string>> panels;
            std::unordered_map<std::string, ecs::Entity> owners;
            for (auto [panelEntity, panel] : context.view<const UiDockPanel>()) {
                panels.insert_or_assign(panel.id, std::pair{panelEntity, panel.title});
                if (const Parent* parent = context.tryGet<const Parent>(panelEntity)) {
                    owners.insert_or_assign(panel.id, parent->entity);
                }
            }
            // A panel the new layout leaves out is hidden as it is let go of, so it never shows loose.
            for (auto [panelEntity, panel, rect] : context.view<const UiDockPanel, UiRect>()) {
                const auto owner = owners.find(panel.id);
                if (owner != owners.end() &&
                    std::ranges::find(dock.pieces, owner->second) != dock.pieces.end() &&
                    !dock.layout.contains(panel.id)) {
                    rect.visible = false;
                }
            }
            DockBuilder(context.commands(), entity, dock, panels).build(owners);
            dock.built = dock.revision;
        }

        // Each area shows its shown panel; the zones show while one of this dock's tabs is dragged.
        for (auto [panelEntity, panel, rect] : context.view<const UiDockPanel, UiRect>()) {
            const std::optional<DockLayout::NodeId> area = dock.layout.areaOf(panel.id);
            if (!area) {
                continue; // another dock's panel, or none's
            }
            const DockLayout::Node& holder = *dock.layout.node(*area);
            rect.visible = holder.panels[holder.active] == panel.id;
        }
        for (auto [tab, part, toggle] : context.view<const UiDockTab, UiToggle>()) {
            if (part.dock == entity) {
                const std::optional<DockLayout::NodeId> area = dock.layout.areaOf(part.panel);
                const DockLayout::Node* holder = area ? dock.layout.node(*area) : nullptr;
                toggle.on = holder != nullptr && holder->panels[holder->active] == part.panel;
            }
        }
        const bool showZones = dragged != nullptr && dragged->dock == entity;
        for (auto [zoneEntity, zone, rect] : context.view<const UiDockZone, UiRect>()) {
            // The row of tabs is always there; the bands over the content only while a tab is dragged.
            if (zone.dock == entity && !context.has<UiContainer>(zoneEntity)) {
                rect.visible = showZones;
            }
        }
    }
}

} // namespace teserra::scene
