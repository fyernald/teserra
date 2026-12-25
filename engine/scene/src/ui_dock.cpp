#include <teserra/scene/ui_dock.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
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

} // namespace teserra::scene
