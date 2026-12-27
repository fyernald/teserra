#include <teserra/editor/panels/camera.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <string>
#include <tuple>

namespace teserra::editor {

namespace {

InspectorOptions cameraOptions() {
    InspectorOptions options{.title = "Camera",
                             .area = DockArea::Right,
                             .entities = sceneCamera,
                             .showName = false,
                             .nothing = "The scene has no camera. Add one to an entity in the Inspector."};
    for (const std::string_view component : kCameraComponents) {
        options.components.emplace_back(component);
    }
    return options;
}

} // namespace

std::vector<ecs::Entity> sceneCamera(Document& document) {
    ecs::World& world = document.world();
    if (const std::vector<ecs::Entity> selected = document.selectedEntities();
        selected.size() == 1 && world.has<renderer::Camera>(selected.front())) {
        return selected;
    }
    ecs::Entity best{};
    std::tuple<i32, u64> bestKey{};
    world.view<const renderer::Camera>().each([&](ecs::Entity entity, const renderer::Camera& camera) {
        if (!camera.target.isNull()) {
            return; // a minimap's camera, not the game's
        }
        const std::tuple<i32, u64> key{camera.order, document.idOf(entity)};
        if (best.isNull() || key < bestKey) {
            best = entity;
            bestKey = key;
        }
    });
    return best.isNull() ? std::vector<ecs::Entity>{} : std::vector<ecs::Entity>{best};
}

CameraPanel::CameraPanel()
    : m_scene(cameraOptions()) {
}

void CameraPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    ecs::World& world = ui.scene().world();
    if (!world.hasResource<ViewSettings>()) {
        world.insertResource<ViewSettings>(ViewSettings{});
    }
    const ViewSettings& settings = world.resource<ViewSettings>();
    // The editor's camera first, a few rows that keep their place; the scene's camera fills the rest.
    const ecs::Entity editor = ui.column(root, Vec2{0.0F}, styles::kPanel, 0.0F, 4.0F,
                                         Vec4{metrics.padding, 4.0F, metrics.padding, 4.0F});
    world.get<scene::UiContainer>(editor).fitHeight = true;
    static_cast<void>(ui.text(editor, "Editor camera", styles::kTextAccent, {0.0F, metrics.rowHeight}));
    const auto row = [&](std::string_view label, std::string tip) {
        const ecs::Entity line =
            ui.row(editor, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, metrics.padding);
        const ecs::Entity words = ui.text(line, std::string(label), styles::kTextMuted, {96.0F, 0.0F});
        ui.tooltip(words, std::move(tip));
        return line;
    };
    const auto speed = [&](std::string_view label, std::string tip, f32 value) {
        const ecs::Entity field = ui.numberField(row(label, std::move(tip)), value, 2, 0.05F);
        scene::UiNumberField& number = world.get<scene::UiNumberField>(field);
        number.min = ViewSettings::kMinSpeed;
        number.max = ViewSettings::kMaxSpeed;
        return field;
    };
    m_panSpeed = speed("Pan speed", "How far the view moves for a drag of the mouse", settings.panSpeed);
    m_zoomSpeed = speed("Zoom speed", "How much a notch of the wheel zooms", settings.zoomSpeed);
    m_wholePixels =
        ui.check(row("Whole pixels", "Keep the view on whole pixels so pixel art does not shimmer"),
                 settings.wholePixels);
    static_cast<void>(ui.text(root, "Scene camera", styles::kTextAccent, {0.0F, metrics.rowHeight}));
    m_scene.build(context, root);
    m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
    m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
}

void CameraPanel::update(EditorContext& context) {
    m_scene.update(context);
    ecs::World& world = context.ui.scene().world();
    ViewSettings& settings = world.resource<ViewSettings>();
    world.resource<ecs::Events<scene::UiValueChanged>>().read(
        m_valueCursor, [&](const scene::UiValueChanged& changed) {
            const scene::UiNumberField* number = world.tryGet<scene::UiNumberField>(changed.entity);
            if (number == nullptr) {
                return;
            }
            const f32 value =
                std::clamp(static_cast<f32>(number->value), ViewSettings::kMinSpeed, ViewSettings::kMaxSpeed);
            if (changed.entity == m_panSpeed) {
                settings.panSpeed = value;
            } else if (changed.entity == m_zoomSpeed) {
                settings.zoomSpeed = value;
            }
        });
    world.resource<ecs::Events<scene::UiToggled>>().read(m_toggleCursor,
                                                         [&](const scene::UiToggled& toggled) {
                                                             if (toggled.entity == m_wholePixels) {
                                                                 settings.wholePixels = toggled.on;
                                                             }
                                                         });
    // Another part of the editor may change them too: the rows show what they are, unless one is in use.
    const auto show = [&](ecs::Entity field, f32 value) {
        scene::UiNumberField& number = world.get<scene::UiNumberField>(field);
        if (!number.dragging && !number.editing) {
            number.value = value;
        }
    };
    show(m_panSpeed, settings.panSpeed);
    show(m_zoomSpeed, settings.zoomSpeed);
    world.get<scene::UiToggle>(m_wholePixels).on = settings.wholePixels;
}

} // namespace teserra::editor
