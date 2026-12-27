#pragma once

// What the views of the edited scene share (the viewport and the game): where a view is in the window and at
// how many pixels the App draws the scene there, and the words a view shows while another one draws it.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>

#include <string>

namespace teserra::editor {

class UiBuilder;

/// The part of the window that a view of the scene shows in, from the last layout.
struct SceneViewArea {
    /// In window coordinates, those of the mouse: empty while the view is not laid out or not shown.
    Rect window{};
    /// The pixels the App draws the scene with there, at the framebuffer's density (a high density display
    /// has more than the window's).
    UVec2 pixels{0U};

    /// Whether the view shows: laid out, visible and at least a pixel wide and high.
    [[nodiscard]] bool shown() const noexcept { return window.size.x >= 1.0F && window.size.y >= 1.0F; }
};

/// Where the rect `view` of the window's scene shows.
[[nodiscard]] SceneViewArea sceneViewArea(ecs::World& window, ecs::Entity view);

/// The words in the middle of `view` that say the scene shows in another view, hidden until
/// showElsewhere() shows them.
[[nodiscard]] ecs::Entity buildElsewhere(UiBuilder& ui, ecs::Entity view, std::string words);

/// Shows the scene's picture in `view` while it draws the scene, and `elsewhere`'s words while it is shown
/// and another view draws it.
void showElsewhere(ecs::World& window, ecs::Entity view, ecs::Entity elsewhere, bool shown, bool draws);

} // namespace teserra::editor
