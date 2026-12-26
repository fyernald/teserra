#pragma once

// The game view of the editor (#1022): the edited scene, or the copy that plays, seen through its own cameras
// with its UI, as the player sees it, beside the viewport, which shows it through the editor's camera. The
// keyboard and the mouse reach the game here while it plays. The App draws the scene into one texture, so a
// view of the window draws it at a time (SceneViews): the one shown, or the one the mouse is over when both
// are.

#include <teserra/core/math.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/panel.hpp>

#include <string_view>

namespace teserra::editor {

/// The game panel.
class GamePanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Game"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Center; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The rect that shows the game: the picture of the App's game view.
    [[nodiscard]] ecs::Entity view() const noexcept { return m_view; }
    /// Whether it drew the scene in the last update: shown, and the view of the window that draws it.
    [[nodiscard]] bool drawsScene() const noexcept { return m_draws; }
    /// The words it shows while another view draws the scene.
    [[nodiscard]] ecs::Entity elsewhereText() const noexcept { return m_elsewhere; }
    /// The words it shows while the scene has no camera to see it through.
    [[nodiscard]] ecs::Entity noCameraText() const noexcept { return m_noCamera; }

private:
    ecs::Entity m_view{};
    ecs::Entity m_elsewhere{};
    ecs::Entity m_noCamera{};
    bool m_draws = false;
};

} // namespace teserra::editor
