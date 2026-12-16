#pragma once

// The debug UI's UI contrast window (#610, #771): the texts of the active scene's UI that are hard to read,
// from scene::collectContrastIssues(): each with the contrast ratio it has, the one it needs, its size and
// both colors. Clicking a row selects the entity in the inspector. A game that looks fine to its maker can be
// unreadable for a player with low vision; this lists what to fix.
//
//   UiContrastWindow contrast;
//   debugUi.addWindow("UI contrast", [&] { contrast.draw(app.scenes(), &app.entityInspector()); });

#include <teserra/scene/scene_manager.hpp>
#include <teserra/scene/ui_contrast.hpp>

#include <vector>

namespace teserra::debugui {

class EntityInspector;

/// Lists the UI texts of the active scene that are under the contrast they need. Main thread; the scene is
/// read only while drawing.
class UiContrastWindow {
public:
    /// Draws into the current ImGui window: the number of texts that fail and a table of them (entity, text,
    /// ratio, the ratio needed, size, colors). With `inspector`, clicking an entity selects it there.
    void draw(scene::SceneManager& scenes, EntityInspector* inspector = nullptr);

    /// What counts as a problem, to change (a game that aims at AAA sets `normal` to kContrastAAA).
    scene::ContrastOptions options{};

private:
    std::vector<scene::ContrastIssue> m_issues; // reused
};

} // namespace teserra::debugui
