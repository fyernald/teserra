#pragma once

// The debug UI's Physics window (#981, docs/architecture/physics.md#seeing-it): how much each scene's solver
// has to do, how long its last step took, and what of it is drawn.
//
//   PhysicsWindow physicsWindow;
//   debugUi.addWindow("Physics", [&] { physicsWindow.draw(app.scenes()); });

#include <teserra/core/types.hpp>
#include <teserra/scene/scene_manager.hpp>

#include <array>

namespace teserra::debugui {

/// The Physics window's state: the times of the active scene's last steps.
class PhysicsWindow {
public:
    /// Draws into the current ImGui window, for each scene with bodies: the counts, the time of the last step
    /// and the switches of its scene::PhysicsDebug; for the active one also a graph of the times.
    void draw(scene::SceneManager& scenes);

private:
    static constexpr usize kHistory = 120;

    void drawScene(scene::Scene& scene, bool active);

    std::array<f32, kHistory> m_milliseconds{};
    usize m_next = 0;
};

} // namespace teserra::debugui
