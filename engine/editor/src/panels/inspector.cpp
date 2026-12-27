#include <teserra/editor/panels/inspector.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/color.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/assets.hpp>
#include <teserra/editor/panels/outliner.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <numbers>

namespace teserra::editor {

namespace {

// The bytes a field of `field`'s type takes; 0 for a string.
usize fieldSize(const ecs::FieldDescriptor& field) noexcept {
    switch (field.type) {
        case ecs::FieldType::Bool:
        case ecs::FieldType::U8:
            return 1;
        case ecs::FieldType::I16:
            return 2;
        case ecs::FieldType::I32:
        case ecs::FieldType::U32:
        case ecs::FieldType::F32:
            return 4;
        case ecs::FieldType::F64:
        case ecs::FieldType::Vec2:
        case ecs::FieldType::Entity:
            return 8;
        case ecs::FieldType::Vec3:
            return 12;
        case ecs::FieldType::Vec4:
        case ecs::FieldType::Quat:
        case ecs::FieldType::Color:
        case ecs::FieldType::Rect:
            return 16;
        case ecs::FieldType::Enum:
            return field.enumSize;
        case ecs::FieldType::String:
            return 0;
    }
    return 0;
}

template <typename T>
T& as(FieldValue& value) noexcept {
    static_assert(sizeof(T) <= sizeof(FieldValue::bytes) && alignof(T) <= alignof(FieldValue));
    return *std::launder(reinterpret_cast<T*>(value.bytes.data()));
}

template <typename T>
const T& as(const FieldValue& value) noexcept {
    static_assert(sizeof(T) <= sizeof(FieldValue::bytes) && alignof(T) <= alignof(FieldValue));
    return *std::launder(reinterpret_cast<const T*>(value.bytes.data()));
}

// A name for the gesture of editing one field of one entity, so its drag is one step of the history.
u64 gestureKey(u64 entity, std::string_view component, std::string_view field) noexcept {
    const usize hash = std::hash<std::string_view>{}(component) * 31U + std::hash<std::string_view>{}(field);
    return (entity * 0x9E3779B97F4A7C15ULL) ^ static_cast<u64>(hash) ^ 1U;
}

// The components the inspector leaves out: the name is above, the parent is set in the outliner, and the
// stable id is the file's.
bool hidden(std::string_view component) noexcept {
    return component == "Name" || component == "StableId" || component == "Parent";
}

// The bounds of a field of whole numbers of `type`.
template <typename T>
T clampedWhole(f64 number) noexcept {
    const f64 low = static_cast<f64>(std::numeric_limits<T>::lowest());
    const f64 high = static_cast<f64>(std::numeric_limits<T>::max());
    return static_cast<T>(std::clamp(std::round(number), low, high));
}

// The smallest and the largest value of a field of whole numbers of `type`.
std::pair<f64, f64> wholeRange(ecs::FieldType type) noexcept {
    const auto range = []<typename T>(T /*unused*/) {
        return std::pair{static_cast<f64>(std::numeric_limits<T>::lowest()),
                         static_cast<f64>(std::numeric_limits<T>::max())};
    };
    switch (type) {
        case ecs::FieldType::I32:
            return range(i32{});
        case ecs::FieldType::U32:
            return range(u32{});
        case ecs::FieldType::I16:
            return range(i16{});
        case ecs::FieldType::U8:
            return range(u8{});
        default:
            return {std::numeric_limits<f64>::lowest(), std::numeric_limits<f64>::max()};
    }
}

constexpr f32 kDegrees = 180.0F / std::numbers::pi_v<f32>;

// A layer over the panels, for the list of a dropdown.
constexpr i16 kPopupLayer = 100;
// The widgets of a color field, by their part: the patch, the code and the alpha, which is the color's
// fourth number part (numberPart()).
constexpr usize kSwatchPart = 0;
constexpr usize kHexPart = 1;
constexpr usize kAlphaPart = 3;

} // namespace

i64 enumValue(const ecs::FieldDescriptor& field, const FieldValue& value) noexcept {
    const std::byte* bytes = value.bytes.data();
    switch (field.enumSize) {
        case 1: {
            u8 raw = 0;
            std::memcpy(&raw, bytes, 1);
            return field.enumSigned ? static_cast<i64>(static_cast<i8>(raw)) : static_cast<i64>(raw);
        }
        case 2: {
            u16 raw = 0;
            std::memcpy(&raw, bytes, 2);
            return field.enumSigned ? static_cast<i64>(static_cast<i16>(raw)) : static_cast<i64>(raw);
        }
        case 4: {
            u32 raw = 0;
            std::memcpy(&raw, bytes, 4);
            return field.enumSigned ? static_cast<i64>(static_cast<i32>(raw)) : static_cast<i64>(raw);
        }
        default: {
            i64 raw = 0;
            std::memcpy(&raw, bytes, 8);
            return raw;
        }
    }
}

void setEnumValue(const ecs::FieldDescriptor& field, FieldValue& value, i64 number) noexcept {
    // The low bytes of the number are the enum's on the little-endian machines the engine runs on.
    std::memcpy(value.bytes.data(), &number, field.enumSize);
}

std::string fieldLabel(std::string_view member) {
    std::string label;
    label.reserve(member.size() + 4);
    for (usize index = 0; index < member.size(); ++index) {
        const char letter = member[index];
        const bool big = letter >= 'A' && letter <= 'Z';
        if (index == 0) {
            label += big || letter < 'a' || letter > 'z' ? letter : static_cast<char>(letter - 'a' + 'A');
            continue;
        }
        if (big) {
            label += ' ';
            label += static_cast<char>(letter - 'A' + 'a');
        } else {
            label += letter;
        }
    }
    return label;
}

std::string componentLabel(std::string_view component) {
    std::string label;
    label.reserve(component.size() + 4);
    const auto isUpper = [](char letter) { return letter >= 'A' && letter <= 'Z'; };
    const auto isLower = [](char letter) { return letter >= 'a' && letter <= 'z'; };
    const auto isDigit = [](char letter) { return letter >= '0' && letter <= '9'; };
    for (usize index = 0; index < component.size(); ++index) {
        const char letter = component[index];
        if (index > 0) {
            const char before = component[index - 1];
            const bool after = index + 1 < component.size();
            // A word starts at a capital after a small letter, at the last capital of a run that a small
            // letter follows ("UIText": "UI Text"), and a number after a letter, with its capitals ("2D").
            const bool word =
                (isUpper(letter) &&
                 (isLower(before) || (isUpper(before) && after && isLower(component[index + 1])))) ||
                (isDigit(letter) && !isDigit(before));
            if (word) {
                label += ' ';
            }
        }
        label += letter;
    }
    return label;
}

usize numberParts(ecs::FieldType type) noexcept {
    switch (type) {
        case ecs::FieldType::I32:
        case ecs::FieldType::U32:
        case ecs::FieldType::I16:
        case ecs::FieldType::U8:
        case ecs::FieldType::F32:
        case ecs::FieldType::F64:
            return 1;
        case ecs::FieldType::Vec2:
            return 2;
        case ecs::FieldType::Vec3:
        case ecs::FieldType::Quat:
            return 3;
        case ecs::FieldType::Vec4:
        case ecs::FieldType::Rect:
            return 4;
        case ecs::FieldType::Color: // a patch, its hex code and its alpha (buildField())
        case ecs::FieldType::Bool:
        case ecs::FieldType::String:
        case ecs::FieldType::Enum:
        case ecs::FieldType::Entity:
            return 0;
    }
    return 0;
}

f64 numberPart(const ecs::FieldDescriptor& field, const FieldValue& value, usize part) noexcept {
    const FieldValue& copy = value;
    switch (field.type) {
        case ecs::FieldType::I32:
            return as<i32>(copy);
        case ecs::FieldType::U32:
            return as<u32>(copy);
        case ecs::FieldType::I16:
            return as<i16>(copy);
        case ecs::FieldType::U8:
            return as<u8>(copy);
        case ecs::FieldType::F32:
            return as<f32>(copy);
        case ecs::FieldType::F64:
            return as<f64>(copy);
        case ecs::FieldType::Vec2:
            return as<Vec2>(copy)[static_cast<Vec2::length_type>(part)];
        case ecs::FieldType::Vec3:
            return as<Vec3>(copy)[static_cast<Vec3::length_type>(part)];
        case ecs::FieldType::Vec4:
            return as<Vec4>(copy)[static_cast<Vec4::length_type>(part)];
        case ecs::FieldType::Quat:
            return (math::eulerAngles(as<Quat>(copy)) * kDegrees)[static_cast<Vec3::length_type>(part)];
        case ecs::FieldType::Rect: {
            const Rect& rect = as<Rect>(copy);
            const std::array parts{rect.position.x, rect.position.y, rect.size.x, rect.size.y};
            return parts[std::min<usize>(part, 3)];
        }
        case ecs::FieldType::Color: {
            const Color& color = as<Color>(copy);
            const std::array parts{color.r, color.g, color.b, color.a};
            return parts[std::min<usize>(part, 3)];
        }
        case ecs::FieldType::Bool:
        case ecs::FieldType::String:
        case ecs::FieldType::Enum:
        case ecs::FieldType::Entity:
            return 0.0;
    }
    return 0.0;
}

void setNumberPart(const ecs::FieldDescriptor& field, FieldValue& value, usize part, f64 wide) noexcept {
    const auto number = static_cast<f32>(wide); // the parts of the vectors, the rotation, a rect and a color
    switch (field.type) {
        case ecs::FieldType::I32:
            as<i32>(value) = clampedWhole<i32>(wide);
            break;
        case ecs::FieldType::U32:
            as<u32>(value) = clampedWhole<u32>(wide);
            break;
        case ecs::FieldType::I16:
            as<i16>(value) = clampedWhole<i16>(wide);
            break;
        case ecs::FieldType::U8:
            as<u8>(value) = clampedWhole<u8>(wide);
            break;
        case ecs::FieldType::F32:
            as<f32>(value) = number;
            break;
        case ecs::FieldType::F64:
            as<f64>(value) = wide;
            break;
        case ecs::FieldType::Vec2:
            as<Vec2>(value)[static_cast<Vec2::length_type>(std::min<usize>(part, 1))] = number;
            break;
        case ecs::FieldType::Vec3:
            as<Vec3>(value)[static_cast<Vec3::length_type>(std::min<usize>(part, 2))] = number;
            break;
        case ecs::FieldType::Vec4:
            as<Vec4>(value)[static_cast<Vec4::length_type>(std::min<usize>(part, 3))] = number;
            break;
        case ecs::FieldType::Quat: {
            // In degrees, as people think of rotations; the quaternion is built again from them.
            Quat& rotation = as<Quat>(value);
            Vec3 angles = math::eulerAngles(rotation) * kDegrees;
            angles[static_cast<Vec3::length_type>(std::min<usize>(part, 2))] = number;
            rotation = math::normalize(Quat(angles / kDegrees));
            break;
        }
        case ecs::FieldType::Rect: {
            Rect& rect = as<Rect>(value);
            std::array parts{rect.position.x, rect.position.y, rect.size.x, rect.size.y};
            parts[std::min<usize>(part, 3)] = number;
            rect = Rect{.position = {parts[0], parts[1]}, .size = {parts[2], parts[3]}};
            break;
        }
        case ecs::FieldType::Color: {
            Color& color = as<Color>(value);
            std::array parts{color.r, color.g, color.b, color.a};
            parts[std::min<usize>(part, 3)] = number;
            color = Color{.r = parts[0], .g = parts[1], .b = parts[2], .a = parts[3]};
            break;
        }
        case ecs::FieldType::Bool:
        case ecs::FieldType::String:
        case ecs::FieldType::Enum:
        case ecs::FieldType::Entity:
            break;
    }
}

void FieldValue::read(const ecs::FieldDescriptor& field, const void* component) {
    const auto* source = static_cast<const std::byte*>(component) + field.offset;
    if (field.type == ecs::FieldType::String) {
        text = *std::launder(reinterpret_cast<const std::string*>(source));
        return;
    }
    std::memcpy(bytes.data(), source, fieldSize(field));
}

void FieldValue::write(const ecs::FieldDescriptor& field, void* component) const {
    auto* target = static_cast<std::byte*>(component) + field.offset;
    if (field.type == ecs::FieldType::String) {
        *std::launder(reinterpret_cast<std::string*>(target)) = text;
        return;
    }
    std::memcpy(target, bytes.data(), fieldSize(field));
}

// ---- the panel ------------------------------------------------------------------------------------------

void InspectorPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    m_root = ui.scrolling(root, styles::kPanel);
    ui.scene().world().get<scene::UiContainer>(m_root).spacing = 4.0F;
    m_message = ui.text(m_root, m_options.nothing, styles::kTextMuted, {0.0F, ui.metrics().rowHeight});
    ecs::World& world = ui.scene().world();
    m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
    m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
    m_submitCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
    m_dropdownCursor = world.resource<ecs::Events<scene::UiDropdownChanged>>().latest();
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_chosenCursor = world.resource<ecs::Events<scene::UiMenuChosen>>().latest();
    m_dropCursor = world.resource<ecs::Events<scene::UiDropped>>().latest();
}

std::vector<ecs::Entity> InspectorPanel::shownEntities(Document& document) const {
    return m_options.entities ? m_options.entities(document) : document.selectedEntities();
}

bool InspectorPanel::shows(std::string_view component) const noexcept {
    return !hidden(component) &&
           (m_options.components.empty() ||
            std::ranges::find(m_options.components, component) != m_options.components.end());
}

std::vector<std::string> InspectorPanel::componentsOf(Document& document, ecs::Entity entity) const {
    std::vector<std::string> names;
    for (const scene::SceneSchema::Entry& entry : document.schema().entries()) {
        if (shows(entry.name) && entry.has(document.world(), entity)) {
            names.emplace_back(entry.name);
        }
    }
    return names;
}

const InspectorPanel::Widget* InspectorPanel::find(ecs::Entity entity) const noexcept {
    const auto found = std::ranges::find(m_widgets, entity, &Widget::entity);
    return found != m_widgets.end() ? &*found : nullptr;
}

ecs::Entity InspectorPanel::widget(std::string_view component, std::string_view field, usize part) const {
    for (const Widget& each : m_widgets) {
        if (each.component == component && each.field->name == field && each.part == part) {
            return each.entity;
        }
    }
    return {};
}

ecs::Entity InspectorPanel::header(std::string_view component) const {
    const auto found = std::ranges::find(m_sections, component, &Section::component);
    return found != m_sections.end() ? found->header : ecs::Entity{};
}

ecs::Entity InspectorPanel::fieldsOf(std::string_view component) const {
    const auto found = std::ranges::find(m_sections, component, &Section::component);
    return found != m_sections.end() ? found->fields : ecs::Entity{};
}

void InspectorPanel::fold(EditorContext& context, const Section& section, bool folded) {
    ecs::World& world = context.ui.scene().world();
    world.get<scene::UiRect>(section.fields).visible = !folded;
    context.ui.setText(section.arrow, std::string(iconText(folded ? Icon::Collapsed : Icon::Expanded)));
    const auto kept = std::ranges::find(m_folded, section.component);
    if (folded && kept == m_folded.end()) {
        m_folded.push_back(section.component);
    } else if (!folded && kept != m_folded.end()) {
        m_folded.erase(kept);
    }
}

ecs::Entity InspectorPanel::removeButton(std::string_view component) const {
    const auto found = std::ranges::find(m_sections, component, &Section::component);
    return found != m_sections.end() ? found->remove : ecs::Entity{};
}

ecs::Entity InspectorPanel::addItem(std::string_view component) const {
    const auto found = std::ranges::find(m_addItems, component, &std::pair<std::string, ecs::Entity>::first);
    return found != m_addItems.end() ? found->second : ecs::Entity{};
}

void InspectorPanel::rebuild(EditorContext& context, ecs::Entity entity) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const EditorMetrics& metrics = ui.metrics();
    if (!m_body.isNull()) {
        world.destroy(m_body); // its rows go with it, in the transform system
    }
    // The lists that open over the panels are at the top of the window, so they go one by one.
    if (!m_addList.isNull()) {
        world.destroy(m_addList);
    }
    for (const auto& [dropdown, list] : m_popups) {
        world.destroy(list);
    }
    m_popups.clear();
    m_body = {};
    m_addList = {};
    m_addTitle = {};
    m_name = {};
    m_addItems.clear();
    m_widgets.clear();
    m_assetFields.clear();
    m_sections.clear();
    Document& document = context.document;
    const std::vector<ecs::Entity> selected = shownEntities(document);
    m_shownSelection = selected.size();
    m_shownId = selected.size() == 1 ? document.idOf(selected.front()) : 0;
    m_shownComponents =
        selected.size() == 1 ? componentsOf(document, selected.front()) : std::vector<std::string>{};
    scene::UiRect& message = world.get<scene::UiRect>(m_message);
    message.visible = selected.size() != 1;
    ui.setText(m_message, selected.empty() ? m_options.nothing
                                           : std::format("{} entities are selected.", selected.size()));
    if (selected.size() != 1) {
        return;
    }

    m_body = ui.column(m_root, Vec2{0.0F}, styles::kPanel, 0.0F, 4.0F);
    world.get<scene::UiContainer>(m_body).fitHeight = true;
    if (m_options.showName) {
        const scene::Name* name = document.world().tryGet<scene::Name>(entity);
        m_name = ui.textField(m_body, name != nullptr ? name->value : std::string(), "Name");
    }
    rebuildAddMenu(context, entity);

    for (const std::string& component : m_shownComponents) {
        const scene::SceneSchema::Entry* entry = document.schema().find(component);
        // The header, which a click folds and unfolds: its arrow, its icon, its name in words, its x.
        const ecs::Entity header = ui.row(m_body, {0.0F, metrics.rowHeight}, styles::kHeader, 0.0F, 4.0F,
                                          Vec4{2.0F, 0.0F, 4.0F, 0.0F});
        window.add<scene::UiButton>(header);
        const ecs::Entity arrow = ui.icon(header, Icon::Expanded, styles::kIconMuted);
        static_cast<void>(ui.icon(header, componentIcon(component), styles::kIconAccent));
        const ecs::Entity title = ui.text(header, componentLabel(component), styles::kTextAccent);
        window.add<scene::UiLayoutItem>(title, scene::UiLayoutItem{.grow = 1.0F});
        const ecs::Entity remove =
            ui.iconButton(header, Icon::Close, "Remove " + componentLabel(component), {20.0F, 0.0F});
        const ecs::Entity fields = ui.column(m_body, Vec2{0.0F}, styles::kPanel, 0.0F, 4.0F);
        world.get<scene::UiContainer>(fields).fitHeight = true;
        const Section& section = m_sections.emplace_back(Section{
            .component = component, .header = header, .arrow = arrow, .fields = fields, .remove = remove});
        fold(context, section, std::ranges::find(m_folded, component) != m_folded.end());
        const bool hasAssets =
            entry != nullptr && std::ranges::any_of(entry->members, [](const scene::SceneMemberInfo& member) {
                return !member.files.empty();
            });
        if (!hasAssets && (entry == nullptr || entry->meta == nullptr || entry->meta->fields.empty())) {
            static_cast<void>(
                ui.text(fields, "No fields to edit here.", styles::kTextMuted, {0.0F, metrics.rowHeight}));
            continue;
        }
        // The assets first, as the design shows a sprite's picture before its numbers.
        for (const scene::SceneMemberInfo& member : entry->members) {
            if (!member.files.empty()) {
                buildAssetField(context, fields, component, member);
            }
        }
        if (entry->meta != nullptr) {
            for (const ecs::FieldDescriptor& field : entry->meta->fields) {
                buildField(context, fields, component, field);
            }
        }
    }
    refresh(context);
}

void InspectorPanel::rebuildAddMenu(EditorContext& context, ecs::Entity entity) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    const EditorMetrics& metrics = ui.metrics();
    Document& document = context.document;
    m_addTitle = ui.button(m_body, "Add component", styles::kButton, {0.0F, metrics.rowHeight});
    window.add<scene::UiMenu>(m_addTitle);
    std::vector<std::string> offered;
    for (const scene::SceneSchema::Entry& entry : document.schema().entries()) {
        if (shows(entry.name) && !entry.has(document.world(), entity)) {
            offered.emplace_back(entry.name);
        }
    }
    // A long list scrolls: at most twelve rows show.
    const f32 shown = static_cast<f32>(std::min<usize>(offered.size(), 12));
    m_addList = ui.scrolling({}, styles::kMenuList, 0.0F);
    window.world().get<scene::UiRect>(m_addList) =
        scene::UiRect{.anchorMin = Vec2{0.0F},
                      .anchorMax = Vec2{0.0F},
                      .pivot = Vec2{0.0F, 1.0F},
                      .size = Vec2{metrics.menuWidth, (shown * metrics.rowHeight) + 12.0F},
                      .layer = kPopupLayer,
                      .visible = false,
                      .blocksInput = true};
    window.add<scene::UiMenuList>(m_addList, scene::UiMenuList{.menu = m_addTitle});
    u32 command = 0;
    for (const std::string& component : offered) {
        const ecs::Entity item = ui.row(m_addList, {0.0F, metrics.rowHeight}, styles::kMenuItem, 0.0F, 0.0F,
                                        Vec4{8.0F, 0.0F, 8.0F, 0.0F});
        window.add<scene::UiButton>(item);
        window.add<scene::UiMenuItem>(item, scene::UiMenuItem{.menu = m_addTitle, .command = command++});
        const ecs::Entity words = ui.text(item, component);
        window.add<scene::UiLayoutItem>(words, scene::UiLayoutItem{.grow = 1.0F});
        m_addItems.emplace_back(component, item);
    }
}

void InspectorPanel::buildField(EditorContext& context, ecs::Entity parent, const std::string& component,
                                const ecs::FieldDescriptor& field) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    const EditorMetrics& metrics = ui.metrics();
    // Three numbers and their tags do not fit beside the label: they have a line of their own below it.
    const usize parts = numberParts(field.type);
    const bool ownLine = parts > 2;
    const Vec4 indent{metrics.padding, 0.0F, 0.0F, 0.0F};
    const ecs::Entity row =
        ownLine ? ui.column(parent, {0.0F, 2.0F * metrics.rowHeight}, styles::kPanel, 0.0F, 0.0F, indent)
                : ui.row(parent, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, 4.0F, indent);
    const ecs::Entity label = ui.text(row, fieldLabel(field.name), styles::kTextMuted);
    window.add<scene::UiLayoutItem>(label, scene::UiLayoutItem{.grow = ownLine ? 1.0F : metrics.labelWidth});
    const ecs::Entity value =
        ui.row(row, Vec2{0.0F}, styles::kPanel, ownLine ? 1.0F : 1.0F - metrics.labelWidth, 2.0F);
    const auto add = [&](ecs::Entity entity, usize part) {
        m_widgets.push_back({.entity = entity, .component = component, .field = &field, .part = part});
    };
    const bool whole = field.type == ecs::FieldType::I32 || field.type == ecs::FieldType::U32 ||
                       field.type == ecs::FieldType::I16 || field.type == ecs::FieldType::U8;
    // The axes of a vector or a rotation are tagged with their letter in their color.
    const bool axes = field.type == ecs::FieldType::Vec2 || field.type == ecs::FieldType::Vec3 ||
                      field.type == ecs::FieldType::Vec4 || field.type == ecs::FieldType::Quat;
    if (parts > 0) {
        for (usize part = 0; part < parts; ++part) {
            if (axes) {
                static constexpr std::array<std::string_view, 4> kLetters{"X", "Y", "Z", "W"};
                const ecs::Entity tag =
                    ui.box(value, Vec2{metrics.rowHeight - 6.0F, metrics.rowHeight}, styles::axisStyle(part));
                const ecs::Entity letter = ui.text(tag, std::string(kLetters[std::min<usize>(part, 3)]),
                                                   styles::kText, Vec2{0.0F}, true);
                window.world().get<scene::UiRect>(letter) = scene::UiRect::filled();
            }
            // A number longer than its field is cut at the field's edge, not drawn over the next one.
            const ecs::Entity place = ui.space(value, Vec2{0.0F});
            window.add<scene::UiLayoutItem>(place, scene::UiLayoutItem{.grow = 1.0F});
            window.world().get<scene::UiRect>(place).clipChildren = true;
            const ecs::Entity number = ui.numberField(place, 0.0F, whole ? 0U : 3U, whole ? 1.0F : 0.0F);
            window.world().get<scene::UiRect>(number) = scene::UiRect::filled();
            if (whole) {
                // A whole number is kept in what its type holds, as it is typed or dragged.
                const auto [low, high] = wholeRange(field.type);
                scene::UiNumberField& limits = window.world().get<scene::UiNumberField>(number);
                limits.min = low;
                limits.max = high;
            }
            add(number, part);
        }
        return;
    }
    switch (field.type) {
        case ecs::FieldType::Bool:
            add(ui.check(value, false), 0);
            break;
        case ecs::FieldType::String:
            add(ui.textField(value, std::string()), 0);
            break;
        case ecs::FieldType::Enum: {
            // A field that opens the list of the enumeration's names, over the panels.
            const ecs::Entity dropdown =
                ui.button(value, std::string(), styles::kField, {0.0F, metrics.rowHeight});
            window.add<scene::UiLayoutItem>(dropdown, scene::UiLayoutItem{.grow = 1.0F});
            window.add<scene::UiDropdown>(dropdown);
            const ecs::Entity list = ui.column({}, Vec2{0.0F}, styles::kMenuList, 0.0F, 0.0F, Vec4{2.0F});
            window.world().get<scene::UiRect>(list) = scene::UiRect{
                .anchorMin = Vec2{0.0F},
                .anchorMax = Vec2{0.0F},
                .pivot = Vec2{0.0F, 1.0F},
                .size = Vec2{metrics.menuWidth * 0.75F,
                             (static_cast<f32>(field.enumValues.size()) * metrics.rowHeight) + 4.0F},
                .layer = kPopupLayer,
                .visible = false,
                .blocksInput = true};
            window.add<scene::UiDropdownList>(list, scene::UiDropdownList{.dropdown = dropdown});
            u32 index = 0;
            for (const ecs::EnumValue& option : field.enumValues) {
                const ecs::Entity item =
                    ui.button(list, std::string(option.name), styles::kMenuItem, {0.0F, metrics.rowHeight});
                window.add<scene::UiDropdownOption>(
                    item, scene::UiDropdownOption{.dropdown = dropdown, .index = index++});
            }
            m_popups.emplace_back(dropdown, list);
            add(dropdown, 0);
            break;
        }
        case ecs::FieldType::Entity:
            add(ui.text(value, std::string(), styles::kTextMuted), 0);
            break;
        case ecs::FieldType::Color: {
            // A patch of the color, its sRGB code to type, and its alpha from 0 to 1.
            const f32 side = metrics.rowHeight - 4.0F;
            const ecs::Entity place = ui.space(value, Vec2{side, 0.0F});
            const ecs::Entity swatch =
                ui.rect(place, scene::UiRect{.size = Vec2{side, side}}, styles::kSwatch);
            add(swatch, kSwatchPart);
            const ecs::Entity code = ui.textField(value, std::string(), "#rrggbb");
            window.world().get<scene::UiLayoutItem>(code).grow = 2.0F; // the code is wider than the alpha
            add(code, kHexPart);
            const ecs::Entity alpha = ui.numberField(value, 1.0F, 3U, 0.0F);
            scene::UiNumberField& limits = window.world().get<scene::UiNumberField>(alpha);
            limits.min = 0.0;
            limits.max = 1.0;
            add(alpha, kAlphaPart);
            break;
        }
        default:
            break;
    }
}

void InspectorPanel::buildAssetField(EditorContext& context, ecs::Entity parent, const std::string& component,
                                     const scene::SceneMemberInfo& member) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    const EditorMetrics& metrics = ui.metrics();
    const ecs::Entity row = ui.row(parent, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, 4.0F,
                                   Vec4{metrics.padding, 0.0F, 0.0F, 0.0F});
    const ecs::Entity label = ui.text(row, fieldLabel(member.name), styles::kTextMuted);
    window.add<scene::UiLayoutItem>(label, scene::UiLayoutItem{.grow = metrics.labelWidth});
    // The path in a field-like box, where a tile of the assets is dropped.
    const ecs::Entity field = ui.box(row, Vec2{0.0F}, styles::kField, 1.0F - metrics.labelWidth);
    window.add<scene::UiDropTarget>(field, scene::UiDropTarget{.accepts = kAssetDragKind});
    window.world().get<scene::UiRect>(field).blocksInput = true;
    const ecs::Entity path = ui.text(field, std::string(), styles::kText);
    window.world().get<scene::UiRect>(path) = scene::UiRect::filled(4.0F);
    window.add<scene::UiTextFit>(path);
    ui.tooltip(field, std::format("Drop a file here from the assets ({})", member.files));
    m_assetFields.push_back({.entity = field,
                             .path = path,
                             .component = component,
                             .member = std::string(member.name),
                             .files = std::string(member.files)});
}

void InspectorPanel::dropAsset(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    const AssetDrag* drag = world.tryResource<AssetDrag>();
    world.resource<ecs::Events<scene::UiDropped>>().read(m_dropCursor, [&](const scene::UiDropped& dropped) {
        const auto field = std::ranges::find(m_assetFields, dropped.target, &AssetField::entity);
        if (field == m_assetFields.end() || drag == nullptr || dropped.entity != drag->tile) {
            return;
        }
        // Only a file of an extension that the member takes.
        const usize dot = drag->path.rfind('.');
        const std::string_view extension =
            dot == std::string::npos ? std::string_view() : std::string_view(drag->path).substr(dot + 1);
        bool takes = false;
        for (usize start = 0; start < field->files.size();) {
            const usize end = std::min(field->files.find(' ', start), field->files.size());
            takes = takes || std::string_view(field->files).substr(start, end - start) == extension;
            start = end + 1;
        }
        Document& document = context.document;
        const ecs::Entity entity = document.entity(m_shownId);
        const scene::SceneSchema::Entry* entry = document.schema().find(field->component);
        if (!takes || entity.isNull() || entry == nullptr) {
            return;
        }
        assets::JsonWriter json;
        json.string(drag->path);
        const std::array touched{entity};
        const Result<void> changed = document.change(
            std::format("Set {} {}", field->component, field->member), touched,
            [&](ecs::World& edited) -> Result<void> {
                return scene::setCodecMember(*entry, entry->get(edited, entity), field->member, json.text(),
                                             document.options().assets);
            });
        if (!changed) {
            TESERRA_LOG_WARN(LogCategory::App, "'{}' was not set: {}", drag->path, changed.error());
        }
    });
}

ecs::Entity InspectorPanel::assetField(std::string_view component, std::string_view member) const {
    for (const AssetField& field : m_assetFields) {
        if (field.component == component && field.member == member) {
            return field.entity;
        }
    }
    return {};
}

void InspectorPanel::edit(EditorContext& context, const Widget& widget, const FieldValue& value, bool merge) {
    Document& document = context.document;
    const ecs::Entity entity = document.entity(m_shownId);
    const scene::SceneSchema::Entry* entry = document.schema().find(widget.component);
    if (entity.isNull() || entry == nullptr) {
        return;
    }
    const std::array touched{entity};
    const ecs::FieldDescriptor& field = *widget.field;
    const std::string& component = widget.component;
    static_cast<void>(document.change(
        std::format("Edit {} {}", component, field.name), touched,
        [&](ecs::World& edited) -> Result<void> {
            void* target = entry->get(edited, entity);
            TESERRA_ASSERT(target != nullptr, "Editing {} of an entity without it", component);
            value.write(field, target);
            return {};
        },
        ChangeOptions{.mergeKey = merge ? gestureKey(m_shownId, component, field.name) : 0}));
    if (!merge) {
        document.closeGesture();
    }
}

void InspectorPanel::refresh(EditorContext& context) {
    Document& document = context.document;
    ecs::World& world = context.ui.scene().world();
    const ecs::Entity entity = document.entity(m_shownId);
    if (entity.isNull()) {
        return;
    }
    const ecs::Entity focused = world.resource<scene::UiFocus>().focused;
    if (!m_name.isNull() && m_name != focused) {
        const scene::Name* name = document.world().tryGet<scene::Name>(entity);
        const std::string_view shown = name != nullptr ? std::string_view(name->value) : std::string_view();
        if (scene::UiTextInput& input = world.get<scene::UiTextInput>(m_name); input.text != shown) {
            input.text = std::string(shown);
        }
    }
    for (const Widget& widget : m_widgets) {
        const scene::SceneSchema::Entry* entry = document.schema().find(widget.component);
        const void* memory = entry != nullptr ? entry->get(document.world(), entity) : nullptr;
        if (memory == nullptr || widget.entity == focused) {
            continue;
        }
        const ecs::FieldDescriptor& field = *widget.field;
        FieldValue value;
        value.read(field, memory);
        if (field.type == ecs::FieldType::Color && widget.part != kAlphaPart) {
            const Color& color = as<Color>(value);
            if (widget.part == kSwatchPart) {
                world.get<scene::SpriteRenderer>(widget.entity).tint =
                    Color{.r = color.r, .g = color.g, .b = color.b, .a = 1.0F};
            } else if (scene::UiTextInput& input = world.get<scene::UiTextInput>(widget.entity);
                       input.text != hexFromColor(color)) {
                input.text = hexFromColor(color);
            }
        } else if (scene::UiNumberField* number = world.tryGet<scene::UiNumberField>(widget.entity)) {
            if (!number->dragging && !number->editing) {
                number->value = numberPart(field, value, widget.part);
            }
        } else if (scene::UiToggle* toggle = world.tryGet<scene::UiToggle>(widget.entity)) {
            toggle->on = as<bool>(value);
        } else if (scene::UiTextInput* input = world.tryGet<scene::UiTextInput>(widget.entity)) {
            if (input->text != value.text) {
                input->text = value.text;
            }
        } else if (scene::UiDropdown* dropdown = world.tryGet<scene::UiDropdown>(widget.entity)) {
            const i64 current = enumValue(field, value);
            const auto option = std::ranges::find(field.enumValues, current, &ecs::EnumValue::value);
            dropdown->selected = static_cast<u32>(option - field.enumValues.begin());
        } else {
            const ecs::Entity reference = as<ecs::Entity>(value);
            context.ui.setText(widget.entity,
                               reference.isNull() ? std::string("None") : std::format("{}", reference));
        }
    }
    // The paths of the asset members, or None.
    for (const AssetField& field : m_assetFields) {
        const scene::SceneSchema::Entry* entry = document.schema().find(field.component);
        const void* memory = entry != nullptr ? entry->get(document.world(), entity) : nullptr;
        std::string shown = "None";
        if (memory != nullptr) {
            if (const std::optional<std::string> json =
                    scene::codecMemberJson(*entry, memory, field.member, document.options().assets)) {
                const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(*json);
                if (parsed) {
                    shown = std::string(parsed->root().asString().value_or(*json));
                }
            }
        }
        context.ui.setText(field.path, shown);
    }
    // The lists of the dropdowns hang under their fields.
    for (const auto& [dropdown, list] : m_popups) {
        if (const scene::UiResolved* field = world.tryGet<scene::UiResolved>(dropdown)) {
            world.get<scene::UiRect>(list).position = field->rect.position;
        }
    }
    if (const scene::UiResolved* title = world.tryGet<scene::UiResolved>(m_addTitle); title != nullptr) {
        world.get<scene::UiRect>(m_addList).position = title->rect.position;
    }
}

void InspectorPanel::update(EditorContext& context) {
    Document& document = context.document;
    ecs::World& world = context.ui.scene().world();
    const std::vector<ecs::Entity> selected = shownEntities(document);
    const u64 id = selected.size() == 1 ? document.idOf(selected.front()) : 0;
    const bool same = selected.size() == m_shownSelection && id == m_shownId &&
                      (id == 0 || componentsOf(document, selected.front()) == m_shownComponents);
    if (same && id != 0) {
        dropAsset(context);
        // What the user did with the rows of the shown entity.
        world.resource<ecs::Events<scene::UiValueChanged>>().read(
            m_valueCursor, [&](const scene::UiValueChanged& changed) {
                const Widget* widget = find(changed.entity);
                const scene::UiNumberField* number = world.tryGet<scene::UiNumberField>(changed.entity);
                if (widget == nullptr || number == nullptr) {
                    return;
                }
                const scene::SceneSchema::Entry* entry = document.schema().find(widget->component);
                const void* memory =
                    entry != nullptr ? entry->get(document.world(), selected.front()) : nullptr;
                if (memory == nullptr) {
                    return;
                }
                FieldValue value;
                value.read(*widget->field, memory);
                setNumberPart(*widget->field, value, widget->part,
                              number->value); // exact, not the event's f32
                edit(context, *widget, value, number->dragging);
                m_dragging = m_dragging || number->dragging;
            });
        world.resource<ecs::Events<scene::UiToggled>>().read(
            m_toggleCursor, [&](const scene::UiToggled& toggled) {
                if (const Widget* widget = find(toggled.entity);
                    widget != nullptr && widget->field->type == ecs::FieldType::Bool) {
                    FieldValue value;
                    as<bool>(value) = toggled.on;
                    edit(context, *widget, value, false);
                }
            });
        world.resource<ecs::Events<scene::UiDropdownChanged>>().read(
            m_dropdownCursor, [&](const scene::UiDropdownChanged& changed) {
                const Widget* widget = find(changed.entity);
                if (widget == nullptr || changed.selected >= widget->field->enumValues.size()) {
                    return;
                }
                FieldValue value;
                setEnumValue(*widget->field, value, widget->field->enumValues[changed.selected].value);
                edit(context, *widget, value, false);
            });
        // Text is taken when Enter is pressed or the field loses the keys.
        const auto commitText = [&](ecs::Entity field) {
            const scene::UiTextInput* input = world.tryGet<scene::UiTextInput>(field);
            if (input == nullptr) {
                return;
            }
            if (!m_name.isNull() && field == m_name) {
                const scene::Name* name = document.world().tryGet<scene::Name>(selected.front());
                if (name == nullptr || name->value != input->text) {
                    static_cast<void>(rename(document, selected.front(), input->text));
                }
            } else if (const Widget* widget = find(field);
                       widget != nullptr && widget->field->type == ecs::FieldType::String) {
                FieldValue value;
                value.text = input->text;
                edit(context, *widget, value, false);
            } else if (widget != nullptr && widget->field->type == ecs::FieldType::Color) {
                // A code that reads as a color takes the place of red, green and blue; alpha stays.
                const scene::SceneSchema::Entry* entry = document.schema().find(widget->component);
                const void* memory =
                    entry != nullptr ? entry->get(document.world(), selected.front()) : nullptr;
                if (memory == nullptr) {
                    return;
                }
                FieldValue value;
                value.read(*widget->field, memory);
                Color& color = as<Color>(value);
                if (const std::optional<Color> typed = colorFromHex(input->text);
                    typed && hexFromColor(color) != hexFromColor(*typed)) {
                    color = Color{.r = typed->r, .g = typed->g, .b = typed->b, .a = color.a};
                    edit(context, *widget, value, false);
                }
                // The field shows the color's code as it is written, also while it keeps the keys: what was
                // typed, in lower case, or the code from before when what was typed is not one.
                world.get<scene::UiTextInput>(field).text = hexFromColor(color);
            }
        };
        world.resource<ecs::Events<scene::UiTextSubmitted>>().read(
            m_submitCursor, [&](const scene::UiTextSubmitted& submitted) { commitText(submitted.entity); });
        const ecs::Entity focused = world.resource<scene::UiFocus>().focused;
        if (focused != m_focused && !m_focused.isNull() && world.isAlive(m_focused) &&
            world.has<scene::UiTextInput>(m_focused) && !world.has<scene::UiNumberField>(m_focused)) {
            commitText(m_focused);
        }
        m_focused = focused;
        world.resource<ecs::Events<scene::UiClicked>>().read(
            m_clickCursor, [&](const scene::UiClicked& click) {
                if (const auto removed = std::ranges::find(m_sections, click.entity, &Section::remove);
                    removed != m_sections.end()) {
                    static_cast<void>(removeComponent(document, selected.front(), removed->component));
                } else if (const auto folded = std::ranges::find(m_sections, click.entity, &Section::header);
                           folded != m_sections.end()) {
                    fold(context, *folded, world.get<scene::UiRect>(folded->fields).visible);
                }
            });
        world.resource<ecs::Events<scene::UiMenuChosen>>().read(
            m_chosenCursor, [&](const scene::UiMenuChosen& chosen) {
                if (chosen.menu == m_addTitle && chosen.command < m_addItems.size()) {
                    static_cast<void>(
                        addComponent(document, selected.front(), m_addItems[chosen.command].first));
                }
            });
    } else {
        // A new entity or new components: what was sent for the old rows is not theirs.
        m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
        m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
        m_submitCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
        m_dropdownCursor = world.resource<ecs::Events<scene::UiDropdownChanged>>().latest();
        m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
        m_chosenCursor = world.resource<ecs::Events<scene::UiMenuChosen>>().latest();
        m_dropCursor = world.resource<ecs::Events<scene::UiDropped>>().latest();
        m_focused = {};
    }
    // A drag is one step of the history until no field is dragged any more.
    if (m_dragging && std::ranges::none_of(m_widgets, [&](const Widget& widget) {
            const scene::UiNumberField* number = world.tryGet<scene::UiNumberField>(widget.entity);
            return number != nullptr && number->dragging;
        })) {
        document.closeGesture();
        m_dragging = false;
    }

    const std::vector<ecs::Entity> now = shownEntities(document);
    const u64 nowId = now.size() == 1 ? document.idOf(now.front()) : 0;
    const bool sameComponents = nowId != 0 && componentsOf(document, now.front()) == m_shownComponents;
    if (nowId != m_shownId && m_shownId != 0 && sameComponents) {
        // Another entity with the same components: the rows stay and show its values.
        showEntity(context, nowId);
    } else if (now.size() != m_shownSelection || nowId != m_shownId || (nowId != 0 && !sameComponents)) {
        rebuild(context, now.size() == 1 ? now.front() : ecs::Entity{});
    } else {
        refresh(context);
    }
}

void InspectorPanel::showEntity(EditorContext& context, u64 id) {
    ecs::World& world = context.ui.scene().world();
    // What was being typed belonged to the entity shown before: it is dropped, as when the rows were made
    // again.
    ecs::Entity& focused = world.resource<scene::UiFocus>().focused;
    if (focused == m_name || find(focused) != nullptr) {
        focused = {};
    }
    for (const Widget& widget : m_widgets) {
        if (scene::UiNumberField* number = world.tryGet<scene::UiNumberField>(widget.entity)) {
            number->editing = false;
            number->dragging = false;
            number->pressed = false;
        }
    }
    m_shownId = id;
    m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
    refresh(context);
}

} // namespace teserra::editor
