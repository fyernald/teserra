#pragma once

// The debug UI's State machines window (#606): where every state machine and animator of every scene is, so
// an enemy stuck in Chase or a hero that never leaves its attack shows at a glance. Each row is an entity
// with its state and how long it has been there (for an animator, how far its clip has played); clicking the
// entity selects it in the inspector.
//
//   StateMachineWindow machines;
//   debugUi.addWindow("State machines", [&] { machines.draw(app.scenes(), &app.entityInspector()); });

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/scene/scene_manager.hpp>

#include <string_view>
#include <vector>

namespace teserra::ecs {
class World;
}

namespace teserra::debugui {

class EntityInspector;

/// What a row of the State machines window is about.
enum class MachineKind : u8 {
    StateMachine, ///< a scene::StateMachine
    Animator,     ///< a scene::Animator
};

/// One row of the State machines window: an entity's machine and where it is.
struct MachineRow {
    /// The entity that has the machine.
    ecs::Entity entity{};
    /// Whether the row is a StateMachine or an Animator.
    MachineKind kind = MachineKind::StateMachine;
    /// The name of the current state; empty before the machine first ran.
    std::string_view state;
    /// A state machine: seconds in its state. An animator: seconds into the clip its player plays.
    f32 seconds = 0.0F;
    /// A state machine: a state change is waiting (request(), or the first state before the first run). An
    /// animator: its player is still blending from the clip of the state before.
    bool pending = false;
};

/// Fills `rows` with every StateMachine of `world`, then every Animator, each in the order of its view. The
/// names point into the machines' definitions: use the rows before the world changes.
void collectMachines(ecs::World& world, std::vector<MachineRow>& rows);

/// Shows the state machines and animators of the scenes. Main thread; the scenes are read only while drawing.
class StateMachineWindow {
public:
    /// Draws into the current ImGui window, for every scene of `scenes` (the active one first and open), a
    /// table of its machines: the entity, the kind, the state and the time; a state change that waits or a
    /// blend is marked. With `inspector`, clicking an entity selects it there.
    void draw(scene::SceneManager& scenes, EntityInspector* inspector = nullptr);

private:
    void drawScene(scene::Scene& scene, bool active, EntityInspector* inspector);

    std::vector<MachineRow> m_rows; // the rows of the scene being drawn, reused
};

} // namespace teserra::debugui
