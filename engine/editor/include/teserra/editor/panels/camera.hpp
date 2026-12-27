#pragma once

// The Camera tab (docs/architecture/editor.md#camera, #1032): beside the Inspector, the game's camera of the
// scene, with the same rows and edits as the Inspector shows for it (its projection, follow, limits, zoom and
// shake), and the editor's camera of the viewport: how fast it pans and zooms, and whether it stays on whole
// pixels.

#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/panels/inspector.hpp>

#include <array>
#include <string_view>
#include <vector>

namespace teserra::editor {

/// The components of a camera that the Camera tab shows and offers to add, in the schema's names.
inline constexpr std::array<std::string_view, 5> kCameraComponents{"Camera", "CameraFollow", "CameraLimits",
                                                                   "CameraZoom", "CameraShake"};

/// The camera the game sees the scene through, as the Camera tab shows it: the selected entity when it is
/// the only one selected and has a Camera, else the camera of the scene's main target with the lowest order,
/// and the oldest of those. Empty when the scene has no camera.
[[nodiscard]] std::vector<ecs::Entity> sceneCamera(Document& document);

/// The Camera panel.
class CameraPanel final : public Panel {
public:
    CameraPanel();

    [[nodiscard]] std::string_view title() const noexcept override { return "Camera"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Right; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The rows of the scene's camera: an inspector of sceneCamera().
    [[nodiscard]] InspectorPanel& sceneRows() noexcept { return m_scene; }
    /// The field of ViewSettings::panSpeed.
    [[nodiscard]] ecs::Entity panSpeedField() const noexcept { return m_panSpeed; }
    /// The field of ViewSettings::zoomSpeed.
    [[nodiscard]] ecs::Entity zoomSpeedField() const noexcept { return m_zoomSpeed; }
    /// The check of ViewSettings::wholePixels.
    [[nodiscard]] ecs::Entity wholePixelsCheck() const noexcept { return m_wholePixels; }

private:
    InspectorPanel m_scene;
    ecs::Entity m_panSpeed{};
    ecs::Entity m_zoomSpeed{};
    ecs::Entity m_wholePixels{};
    ecs::EventCursor m_valueCursor;
    ecs::EventCursor m_toggleCursor;
};

} // namespace teserra::editor
