#pragma once

// The debug UI's Behavior trees window (#686, #681): every agent with a behavior tree in every scene, how its
// last tick ended and which leaf is running, and, for the agent selected in the inspector, its tree with the
// running nodes marked and its blackboard. A guard that stands still shows which condition keeps it there.
//
//   BehaviorTreeWindow trees;
//   debugUi.addWindow("Behavior trees", [&] { trees.draw(app.scenes(), &app.entityInspector()); });

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/scene/behavior_tree.hpp>
#include <teserra/scene/scene_manager.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class World;
}

namespace teserra::debugui {

class EntityInspector;

/// One row of the Behavior trees window: an entity's agent and what it did in its last tick.
struct AgentRow {
    /// The entity that has the BehaviorTree.
    ecs::Entity entity{};
    /// How the last tick of the whole tree ended; Failure before the first tick.
    scene::BtStatus status = scene::BtStatus::Failure;
    /// How many nodes were running at the end of the last tick.
    u32 running = 0;
    /// The name of the first action that was running, or empty when none was or it has no name.
    std::string_view action{};
};

/// Fills `rows` with every BehaviorTree of `world`, in the order of its view. The names point into the trees'
/// definitions: use the rows before the world changes.
void collectAgents(ecs::World& world, std::vector<AgentRow>& rows);

/// A node of a tree in one line: its type and what it needs, such as "Cooldown 2 s", "Repeater x3" or
/// "Action: chase"; an index that is not a node of `def` gives an empty string.
[[nodiscard]] std::string describeNode(const scene::BehaviorTreeDef& def, u32 node);

/// A blackboard value as text: `true`, `42`, `1.5`, `(1, 2)` or an entity.
[[nodiscard]] std::string describeValue(const scene::Blackboard::Value& value);

/// Shows the behavior trees of the scenes. Main thread; the scenes are read only while drawing.
class BehaviorTreeWindow {
public:
    /// Draws into the current ImGui window, for every scene of `scenes` (the active one first and open), a
    /// table of its agents: the entity, the last status, the running action and the number of running nodes.
    /// With `inspector`, clicking an entity selects it there, and the selected agent's tree and blackboard
    /// are drawn under its scene's table.
    void draw(scene::SceneManager& scenes, EntityInspector* inspector = nullptr);

private:
    void drawScene(scene::Scene& scene, bool active, EntityInspector* inspector);
    void drawAgent(const scene::BehaviorTree& tree);
    void drawNode(const scene::BehaviorTreeDef& def, u32 node, int depth);

    std::vector<AgentRow> m_rows;  // the rows of the scene being drawn, reused
    std::vector<bool> m_isRunning; // by node, for the agent being drawn
    int m_nextId = 0;              // ImGui ids of the nodes of the agent being drawn
};

} // namespace teserra::debugui
